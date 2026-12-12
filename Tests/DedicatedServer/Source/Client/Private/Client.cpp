#include "Protocol.h"
#include <charconv>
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

    struct Client
    {
        UdpClient Session{Ipv4Endpoint::Loopback(0)};
        ClientNetworkObjects Objects;
        NetworkId Id = NetworkId::Invalid;
        UdpConnectionId Connection = 0;
        float LastPosition = 0;
        bool Owner = false;

        void RunSession(Ipv4Endpoint server, bool reconnect)
        {
            Check(Session.Connect(server));
            SharedPtr<Replica> live = nullptr;
            std::optional<uint32_t> revision;
            const uint32_t initial = reconnect ? 1 : 0;
            std::optional<float> firstPosition;
            bool reported = false;
            const auto deadline = std::chrono::steady_clock::now() + 15s;
            while (std::chrono::steady_clock::now() < deadline)
            {
                Check(Session.Tick());
                while (const auto event = Session.PollEvent())
                {
                    if (event->Type == UdpEventType::Connected)
                    {
                        Require(event->Id && event->Id != Connection, "Reused session ID.");
                        Connection = event->Id;
                    }
                    const auto result = Objects.Handle<Revision>(*event, [&](NetworkId id, uint16_t type)
                    {
                        Require(!live && type == 1 && (!reconnect || id == Id), "Invalid actor identity.");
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
                        const auto expected = Owner && !reconnect ? 1u : 2u;
                        Require(event->Reason == UdpDisconnectReason::Remote && reported && revision == expected &&
                            !live && !Objects.Resolve(Id) && !Objects.LatestTransformTime() && !Session.GetStats(),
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
        probe::Require(argc == 2, "Expected the server port.");
        const std::string_view text = argv[1];
        uint16_t port = 0;
        const auto end = text.data() + text.size();
        const auto result = std::from_chars(text.data(), end, port);
        probe::Require(result.ec == std::errc{} && result.ptr == end && port, "Invalid server port.");
        const auto server = libe::Ipv4Endpoint::Loopback(port);
        probe::Client client;
        client.RunSession(server, false);
        if (client.Owner)
        {
            client.RunSession(server, true);
        }
        std::puts(client.Owner ? "owner" : "observer");
        return 0;
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
