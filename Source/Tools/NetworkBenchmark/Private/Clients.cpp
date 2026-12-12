#include "Benchmark.h"
#include "NetworkObjects.h"
#include <fmt/format.h>
#include <thread>
#include <unordered_map>
#include <vector>

namespace benchmark
{
    using namespace libe;

    namespace
    {
        class Replica final : public Object
        {
        };

        struct Client
        {
            UdpClient Session{Ipv4Endpoint::Loopback(0)};
            ClientNetworkObjects Objects;
            std::unordered_map<NetworkId, SharedRef<Replica>> Live;
            Clock::time_point NextInput{};
            Clock::time_point LastMotion{};
            uint64_t Batches = 0;
            bool Closed = false;

            void Tick(Clock::time_point now, size_t actorCount)
            {
                Check(Session.Tick(now));
                while (const auto event = Session.PollEvent())
                {
                    if (event->Type == UdpEventType::Disconnected &&
                        (event->Reason != UdpDisconnectReason::Remote || Live.size() != actorCount ||
                            !Objects.LatestTransformTime()))
                    {
                        throw std::runtime_error("Client disconnected without a complete view.");
                    }

                    const auto result = Objects.Handle(*event, [&](NetworkId id, uint16_t)
                    {
                        return Live.emplace(id, MakeShared<Replica>()).first->second;
                    }, [&](NetworkId id, const SharedRef<Object>&)
                    {
                        Live.erase(id);
                    });
                    if (result != NetworkObjectResult::Applied)
                    {
                        throw std::runtime_error("Unexpected replication event.");
                    }
                    if (event->Type == UdpEventType::Data)
                    {
                        LastMotion = now;
                        ++Batches;
                    }
                    if (event->Type == UdpEventType::Disconnected)
                    {
                        if (!Live.empty() || Session.GetStats() || Objects.LatestTransformTime())
                        {
                            throw std::runtime_error("Client retained state after disconnect.");
                        }
                        Closed = true;
                    }
                }

                // Input also signals that this client's entire initial view is usable.
                if (!Closed && Live.size() == actorCount && now >= NextInput)
                {
                    Check(Session.Send(Input{}));
                    NextInput = now + kInterval;
                }
            }
        };
    }

    void RunClients(Load load, uint16_t port, const char* log)
    {
        std::vector<Client> clients(load.Clients);
        ResourceLog resources(log);
        for (auto& client : clients)
        {
            Check(client.Session.Connect(Ipv4Endpoint::Loopback(port)));
        }

        size_t remaining = clients.size();
        uint64_t batches = 0;
        while (remaining != 0)
        {
            const auto now = Clock::now();
            for (auto& client : clients)
            {
                if (!client.Closed)
                {
                    client.Tick(now, load.Actors);
                    if (log && client.Batches && now - client.LastMotion >= std::chrono::seconds(5))
                    {
                        throw std::runtime_error("Replication stalled during the soak run.");
                    }
                    if (client.Closed)
                    {
                        --remaining;
                        batches += client.Batches;
                    }
                }
            }
            resources.Sample(now, remaining == 0);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        fmt::print("{}\n", batches);
    }
}
