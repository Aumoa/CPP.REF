#include "Benchmark.h"
#include "NetworkObjects.h"
#include "PlatformProcess.h"
#include <fmt/format.h>
#include <algorithm>
#include <bit>
#include <cstdio>
#include <unordered_map>

namespace benchmark
{
    using namespace libe;
    using namespace std::chrono_literals;

    namespace
    {
        using Reason = UdpDisconnectReason;
        using Event = UdpEventType;

        class ProbeObject final : public Object
        {
        public:
            explicit ProbeObject(size_t& alive) : m_alive(alive)
            {
                ++m_alive;
            }

            virtual ~ProbeObject() noexcept override
            {
                --m_alive;
            }

        private:
            size_t& m_alive;
        };

        struct Slot
        {
            UdpClient Client{Ipv4Endpoint::Loopback(0)};
            ClientNetworkObjects Replicas;
            std::unordered_map<NetworkId, SharedRef<ProbeObject>> Live;
            NetworkId Owned = NetworkId::Invalid;
            UdpConnectionId ClientId = 0;
            UdpConnectionId ServerId = 0;
            Reason ClientClose = Reason::None;
            Reason ServerClose = Reason::None;
            size_t Inputs = 0;
        };

        struct Churn
        {
            // Outlive the objects. A balanced callback count alone cannot detect a retained strong reference.
            size_t Alive = 0;
            UdpServer Server;
            ServerNetworkObjects Objects;
            std::vector<Slot> Slots;
            std::vector<SharedRef<ProbeObject>> Originals;
            std::vector<NetworkTransform> Frame;
            size_t Joined = 0;
            size_t ClientExits = 0;
            size_t ServerExits = 0;
            size_t Timeouts = 0;
            size_t Created = 0;
            size_t Destroyed = 0;
            size_t Cycle = 0;

            explicit Churn(Load load)
                : Server(Ipv4Endpoint::Loopback(0), load.Clients), Slots(load.Clients)
            {
                for (size_t i = 0; i < load.Actors; ++i)
                {
                    const auto& object = Originals.emplace_back(MakeShared<ProbeObject>(Alive));
                    const auto id = Objects.RegisterReplicated(object, 1);
                    if (id == NetworkId::Invalid)
                    {
                        throw std::runtime_error("Cannot register churn object.");
                    }
                    Frame.push_back(NetworkTransform{.Id = id});
                    if (i < Slots.size())
                    {
                        Slots[i].Owned = id;
                    }
                }
            }

            void DrainServer()
            {
                while (const auto event = Server.PollEvent())
                {
                    const auto it = std::ranges::find(Slots, event->Peer, [](const Slot& slot)
                    {
                        return slot.Client.GetLocalEndpoint();
                    });
                    if (it == Slots.end())
                    {
                        throw std::runtime_error("Unknown client endpoint.");
                    }
                    auto& slot = *it;
                    const auto id = event->Id;
                    switch (event->Type)
                    {
                    case Event::ConnectionRequested:
                        Check(Server.Accept(id));
                        break;
                    case Event::Connected:
                        if (slot.ServerId || !Objects.AddConnection(id) || !Objects.SetOwner(slot.Owned, id))
                        {
                            throw std::runtime_error("Failed to assign a fresh connection.");
                        }
                        slot.ServerId = id;
                        ++Joined;
                        break;
                    case Event::ReliableData:
                        ++slot.Inputs;
                        if (id != slot.ServerId || !Objects.ResolveOwned(slot.Owned, id) ||
                            !std::ranges::equal(event->Payload, InputToken()) || slot.Inputs != Cycle)
                        {
                            throw std::runtime_error("Missing, stale or duplicate reliable input.");
                        }
                        break;
                    case Event::Disconnected:
                        if (id != slot.ServerId || event->Reason != slot.ServerClose || !Objects.RemoveConnection(id) ||
                            Server.GetStats(id) || Objects.GetStats(id) || Objects.GetOwner(slot.Owned) ||
                            Objects.ResolveOwned(slot.Owned, id) || !Objects.Resolve(slot.Owned))
                        {
                            throw std::runtime_error("Unexpected disconnect or stale server state.");
                        }
                        slot.ServerId = 0;
                        break;
                    default:
                        throw std::runtime_error("Unexpected server event.");
                    }
                }
            }

            std::array<std::byte, sizeof(size_t)> InputToken() const
            {
                return std::bit_cast<std::array<std::byte, sizeof(size_t)>>(Cycle);
            }

            void DrainClient(Slot& slot)
            {
                while (const auto event = slot.Client.PollEvent())
                {
                    if (event->Type == Event::Connected)
                    {
                        slot.ClientId = event->Id;
                    }
                    const auto result = slot.Replicas.Handle(*event, [&](NetworkId id, uint16_t type)
                    {
                        const auto [it, inserted] = slot.Live.emplace(id, MakeShared<ProbeObject>(Alive));
                        if (!inserted || type != 1)
                        {
                            throw std::runtime_error("Unexpected replica creation.");
                        }
                        ++Created;
                        return it->second;
                    }, [&](NetworkId id, const SharedRef<Object>&)
                    {
                        if (slot.Live.erase(id) != 1)
                        {
                            throw std::runtime_error("Unexpected replica removal.");
                        }
                        ++Destroyed;
                    });
                    if (result != NetworkObjectResult::Applied)
                    {
                        throw std::runtime_error("Invalid replication event.");
                    }
                    if (event->Type == Event::Disconnected)
                    {
                        if (event->Reason != slot.ClientClose || !slot.Live.empty() || slot.Client.GetStats() ||
                            slot.Replicas.LatestTransformTime() || slot.Replicas.Resolve(slot.Owned))
                        {
                            throw std::runtime_error("Unexpected disconnect or stale client state.");
                        }
                        slot.ClientId = 0;
                    }
                }
            }

            void PumpUntil(const char* phase, auto&& complete)
            {
                const auto start = Clock::now();
                const auto timeout = UdpSessionOptions{}.Timeout;
                do
                {
                    const auto now = Clock::now();
                    Check(Server.Tick(now));
                    DrainServer();
                    for (auto& slot : Slots)
                    {
                        // Stop servicing one socket while the other peers keep exchanging heartbeats.
                        if (slot.ClientClose == Reason::Timeout && now - start < timeout + 100ms)
                        {
                            continue;
                        }
                        Check(slot.Client.Tick(now));
                        DrainClient(slot);
                    }
                    if (complete())
                    {
                        return;
                    }
                    PlatformProcess::SleepUntil(now + 2ms);
                } while (Clock::now() - start < timeout + 5s);
                throw std::runtime_error(fmt::format("Cycle {} stalled during {}.", Cycle, phase));
            }

            void Join()
            {
                for (auto& slot : Slots)
                {
                    slot.ClientClose = slot.ServerClose = Reason::None;
                    if (!slot.ClientId)
                    {
                        Check(slot.Client.Connect(Server.GetLocalEndpoint()));
                    }
                }
                PumpUntil("join", [&]
                {
                    const auto error = Objects.Flush(Server);
                    if (error == std::errc::operation_would_block)
                    {
                        return false;
                    }
                    Check(error);
                    return std::ranges::all_of(Slots, [&](const Slot& slot)
                    {
                        return slot.ClientId && slot.ServerId == slot.ClientId && slot.Live.size() == Frame.size() &&
                            slot.Replicas.IsLocalOwner(slot.Owned) &&
                            Server.GetStats(slot.ServerId).value().ReliableWindowUsed == 0;
                    });
                });
            }

            void Exchange()
            {
                const auto time = std::chrono::milliseconds(Cycle);
                Check(Objects.SendTransforms(Server, time, Frame, TransformQuantization{}));
                PumpUntil("motion", [&]
                {
                    return std::ranges::all_of(Slots, [&](const Slot& slot)
                    {
                        return slot.Replicas.LatestTransformTime() == time && slot.Replicas.SampleTransform(slot.Owned, time);
                    });
                });
                for (auto& slot : Slots)
                {
                    Check(slot.Client.SendReliable(InputToken()));
                }
                PumpUntil("input", [&]
                {
                    return std::ranges::all_of(Slots, [&](const Slot& slot)
                    {
                        return slot.Inputs == Cycle && slot.Client.GetStats().value().ReliableWindowUsed == 0;
                    });
                });
            }

            void Leave(size_t cycles)
            {
                for (size_t i = 0; i < Slots.size(); ++i)
                {
                    auto& slot = Slots[i];
                    // Force a silent peer to time out once, then reuse its socket in the final cycle.
                    if (Cycle + 1 == cycles && i == 0)
                    {
                        slot.ClientClose = slot.ServerClose = Reason::Timeout;
                        ++Timeouts;
                    }
                    // Rotate half the slots. Every tenth cycle and the final cycle drain all slots.
                    else if (Cycle == cycles || Cycle % 10 == 0 || (Cycle + i) % 2 == 0)
                    {
                        if ((Cycle / 2 + i) % 2 == 0)
                        {
                            slot.ClientClose = Reason::Local;
                            slot.ServerClose = Reason::Remote;
                            Check(slot.Client.Disconnect());
                            DrainClient(slot);
                            ++ClientExits;
                        }
                        else
                        {
                            slot.ClientClose = Reason::Remote;
                            slot.ServerClose = Reason::Local;
                            Check(Server.Disconnect(slot.ServerId));
                            DrainServer();
                            ++ServerExits;
                        }
                    }
                }

                PumpUntil("leave", [&]
                {
                    return std::ranges::all_of(Slots, [](const Slot& slot)
                    {
                        return slot.ClientClose == Reason::None || (!slot.ServerId && !slot.ClientId);
                    });
                });
                const auto active = static_cast<size_t>(std::ranges::count(Slots, Reason::None, &Slot::ClientClose));
                if (Alive != (active + 1) * Frame.size() || Joined != active + ClientExits + ServerExits + Timeouts ||
                    Created != Joined * Frame.size() || Destroyed != (Joined - active) * Frame.size())
                {
                    throw std::runtime_error("Unbalanced session or replica lifetime.");
                }
            }
        };
    }

    void RunChurn(Load load, size_t cycles)
    {
        Churn test(load);
        const auto start = Clock::now();
        fmt::print("cycle,elapsed_s,joined,client_exits,server_exits,timeouts,created,destroyed,resident_bytes,handles\n");
        for (test.Cycle = 1; test.Cycle <= cycles; ++test.Cycle)
        {
            test.Join();
            test.Exchange();
            test.Leave(cycles);
            const auto resources = SampleResources();
            fmt::print("{},{:.3f},{},{},{},{},{},{},{},{}\n", test.Cycle,
                std::chrono::duration<double>(Clock::now() - start).count(), test.Joined, test.ClientExits,
                test.ServerExits, test.Timeouts, test.Created, test.Destroyed, resources.ResidentBytes, resources.Handles);
            std::fflush(stdout);
        }
    }
}
