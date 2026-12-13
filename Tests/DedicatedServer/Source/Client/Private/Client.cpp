#include "Protocol.h"
#include <cstdio>
#include <string_view>
#include <thread>

namespace probe
{
    using namespace libe;
    using namespace std::chrono_literals;

    class Replica final : public Object
    {
    };

    enum class Phase
    {
        BeforeFailure,
        Start,
        AfterRestart,
        Rejoin,
    };

    struct Client
    {
        UdpClient Session{Ipv4Endpoint::Loopback(0)};
        ClientNetworkObjects Objects;
        NetworkId Id = NetworkId::Invalid;
        UdpConnectionId Connection = 0;
        float LastPosition = 0;
        bool Owner = false;

        void RunSession(Ipv4Endpoint server, Phase phase)
        {
            const bool expectTimeout = phase == Phase::BeforeFailure;
            const bool rejoin = phase == Phase::Rejoin;
            Check(Session.Connect(server));
            SharedPtr<Replica> live = nullptr;
            std::optional<uint32_t> revision;
            const uint32_t initial = rejoin ? 1 : 0;
            std::optional<float> firstPosition;
            bool reported = false;
            bool connected = false;
            const auto deadline = std::chrono::steady_clock::now() + 15s;
            while (std::chrono::steady_clock::now() < deadline)
            {
                const auto error = Session.Tick();
                // A heartbeat or handshake can reach the closed port during the outage.
                const bool outage = (expectTimeout && reported && revision == 1u) ||
                    (phase == Phase::AfterRestart && !connected);
                if (!outage || (error != std::errc::connection_reset && error != std::errc::connection_refused))
                {
                    Check(error);
                }
                while (const auto event = Session.PollEvent())
                {
                    if (event->Type == UdpEventType::Connected)
                    {
                        Require(!connected && event->Id && event->Id != Connection, "Invalid or reused session ID.");
                        connected = true;
                        Connection = event->Id;
                    }
                    const auto result = Objects.Handle<Revision>(*event, [&](NetworkId id, uint16_t type)
                    {
                        Require(!live && type == 1 && (Id == NetworkId::Invalid || id == Id), "Invalid actor identity.");
                        Id = id;
                        live = MakeShared<Replica>();
                        return live;
                    }, [&](NetworkId id, const SharedRef<Object>& object)
                    {
                        Require(id == Id && object == live, "Wrong replica removed.");
                        live = nullptr;
                    }, [&](NetworkId id, const SharedRef<Object>& object, Revision field)
                    {
                        Require(id == Id && object == live && field.Value <= 2 &&
                            (revision ? reported && field.Value == *revision + 1 : field.Value == initial),
                            "Missed, duplicate or stale state revision.");
                        revision = field.Value;
                        firstPosition.reset();
                        reported = false;
                        return true;
                    });
                    Require(result == NetworkObjectResult::Applied, "Unexpected replication event.");
                    if (event->Type == UdpEventType::Disconnected)
                    {
                        const auto expected = expectTimeout || (Owner && !rejoin) ? 1u : 2u;
                        const auto reason = expectTimeout ? UdpDisconnectReason::Timeout : UdpDisconnectReason::Remote;
                        Require(event->Reason == reason && reported && revision == expected &&
                            !live && !Objects.Resolve(Id) && !Objects.IsLocalOwner(Id) && !Objects.LatestTransformTime() &&
                            !Objects.SampleTransform(Id, kOldServerTime) && !Session.GetStats(),
                            "Premature disconnect or stale replica.");
                        return;
                    }
                }

                if (revision && !reported)
                {
                    const auto latest = Objects.LatestTransformTime();
                    const auto pose = latest ? Objects.SampleTransform(Id, *latest) : std::nullopt;
                    if (pose && pose->Position[1] == static_cast<float>(*revision))
                    {
                        Require((*latest >= kOldServerTime) == expectTimeout, "Unexpected server timeline.");
                        Require(pose->Position[2] == 37.0f, "Expected the startup scene's Z coordinate.");
                        if (!firstPosition)
                        {
                            Require(pose->Position[0] > LastPosition, "Simulation restarted or stopped.");
                            firstPosition = pose->Position[0];
                        }
                        else if (pose->Position[0] > *firstPosition)
                        {
                            if (*revision == 0)
                            {
                                Owner = Objects.IsLocalOwner(Id);
                            }
                            Require(Owner == Objects.IsLocalOwner(Id), "Wrong authority after reconnect.");
                            LastPosition = pose->Position[0];
                            Check(Reports::Send(Session, Observed{Id, *revision}));
                            reported = true;
                        }
                    }
                }
                std::this_thread::sleep_for(2ms);
            }
            throw std::runtime_error("Timed out waiting for server replication.");
        }
    };
}

int main(int argc, char** argv)
{
    try
    {
        const bool restart = argc == 3 && std::string_view(argv[2]) == "--restart";
        probe::Require(argc == 2 || restart, "Expected the server port and optional --restart.");
        const auto port = probe::ParsePort(argv[1]);
        probe::Require(port != 0, "Expected a nonzero port.");
        const auto server = libe::Ipv4Endpoint::Loopback(port);
        probe::Client client;
        const auto local = client.Session.GetLocalEndpoint();
        if (restart)
        {
            client.RunSession(server, probe::Phase::BeforeFailure);
            std::puts(client.Owner ? "timeout owner" : "timeout observer");
            std::fflush(stdout);
            client.LastPosition = 0;
        }
        client.RunSession(server, restart ? probe::Phase::AfterRestart : probe::Phase::Start);
        if (client.Owner)
        {
            client.RunSession(server, probe::Phase::Rejoin);
        }
        probe::Require(client.Session.GetLocalEndpoint() == local, "Client socket changed.");
        std::puts(client.Owner ? "owner" : "observer");
        return 0;
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
