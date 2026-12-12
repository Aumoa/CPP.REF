#include "Benchmark.h"
#include "NetworkObjects.h"
#include "PlatformProcess.h"
#include "UdpSimulator.h"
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

        struct Revision
        {
            static constexpr uint16_t kFieldId = 1;
            uint32_t Value = 0;

            void Serialize(Archive& archive)
            {
                archive << Value;
            }
        };

        struct Slot
        {
            UdpClient Client{Ipv4Endpoint::Loopback(0)};
            std::optional<UdpSimulator> Relay;
            ClientNetworkObjects Replicas;
            std::unordered_map<NetworkId, SharedRef<ProbeObject>> Live;
            NetworkId Owned = NetworkId::Invalid;
            UdpConnectionId ClientId = 0;
            UdpConnectionId ServerId = 0;
            Reason ClientClose = Reason::None;
            Reason ServerClose = Reason::None;
            size_t Inputs = 0;
            uint32_t LastRevision = 0;
            float MotionCycle = 0;
            float MotionFrame = 0;
            uint64_t LastRetries = 0;
            uint64_t LostBeforeClose = 0;

            Ipv4Endpoint Peer() const
            {
                return Relay ? Relay->GetLocalEndpoint() : Client.GetLocalEndpoint();
            }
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
            bool Impaired;
            Clock::time_point Now{};
            uint64_t Retries = 0;
            size_t CloseTimeouts = 0;

            Churn(Load load, uint32_t seed)
                : Server(Ipv4Endpoint::Loopback(0), load.Clients), Slots(load.Clients), Impaired(seed != 0)
            {
                if (Impaired)
                {
                    constexpr UdpLinkOptions link
                    {
                        .Delay = 35ms,
                        .Jitter = 15ms,
                        .LossRate = 0.10f,
                        .DuplicateRate = 0.05f,
                        .ReorderRate = 0.15f,
                        .ReorderDelay = 90ms,
                    };
                    for (auto& slot : Slots)
                    {
                        slot.Relay.emplace(slot.Client.GetLocalEndpoint(), Server.GetLocalEndpoint(), UdpSimulationOptions
                        {
                            .ClientToServer = link,
                            .ServerToClient = link,
                            .Seed = seed++,
                        });
                    }
                }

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

            bool ExpectedClose(const Slot& slot, Reason expected, Reason actual)
            {
                if (slot.Relay && expected == Reason::Remote && actual == Reason::Timeout)
                {
                    // The initiator sends only its close after the final input pump.
                    const auto stats = slot.Relay->GetStats();
                    const auto& link = slot.ClientClose == Reason::Local ? stats.ClientToServer : stats.ServerToClient;
                    if (link.Lost == slot.LostBeforeClose + 1)
                    {
                        ++CloseTimeouts;
                        return true;
                    }
                }
                return expected == actual;
            }

            void DrainServer()
            {
                while (const auto event = Server.PollEvent())
                {
                    const auto it = std::ranges::find(Slots, event->Peer, &Slot::Peer);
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
                        if (id != slot.ServerId || !ExpectedClose(slot, slot.ServerClose, event->Reason) ||
                            !Objects.RemoveConnection(id) ||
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
                    const auto result = slot.Replicas.Handle<Revision>(*event, [&](NetworkId id, uint16_t type)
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
                    }, [&](NetworkId id, const SharedRef<Object>&, Revision revision)
                    {
                        if (id != Frame.front().Id || revision.Value <= slot.LastRevision || revision.Value > Cycle)
                        {
                            return false;
                        }
                        slot.LastRevision = revision.Value;
                        return true;
                    });
                    if (result != NetworkObjectResult::Applied)
                    {
                        throw std::runtime_error("Invalid replication event.");
                    }
                    if (Impaired && event->Type == Event::Data)
                    {
                        // The first object carries the cycle and frame ordinal. Older datagrams must not rewind it.
                        const auto pose = slot.Replicas.SampleTransform(Frame.front().Id, std::chrono::milliseconds::max());
                        if (pose)
                        {
                            const auto cycle = pose->Position[0];
                            const auto frame = pose->Position[1];
                            if (cycle < slot.MotionCycle || (cycle == slot.MotionCycle && frame < slot.MotionFrame))
                            {
                                throw std::runtime_error("Reordered motion moved the replica backwards.");
                            }
                            slot.MotionCycle = cycle;
                            slot.MotionFrame = frame;
                        }
                    }
                    if (event->Type == Event::Disconnected)
                    {
                        if (!ExpectedClose(slot, slot.ClientClose, event->Reason) || !slot.Live.empty() ||
                            slot.Client.GetStats() ||
                            slot.Replicas.LatestTransformTime() || slot.Replicas.Resolve(slot.Owned))
                        {
                            throw std::runtime_error("Unexpected disconnect or stale client state.");
                        }
                        slot.ClientId = 0;
                        slot.LastRevision = 0;
                        slot.MotionCycle = slot.MotionFrame = 0;
                        slot.LastRetries = 0;
                    }
                }
            }

            void PumpUntil(const char* phase, auto&& complete)
            {
                const auto start = Impaired ? Now : Clock::now();
                const auto timeout = UdpSessionOptions{}.Timeout;
                do
                {
                    Now = Impaired ? Now + 10ms : Clock::now();
                    Check(Server.Tick(Now));
                    DrainServer();
                    for (auto& slot : Slots)
                    {
                        // Stop servicing one socket while the other peers keep exchanging heartbeats.
                        if (slot.ClientClose != Reason::Timeout || Now - start >= timeout + 100ms)
                        {
                            Check(slot.Client.Tick(Now));
                            DrainClient(slot);
                        }
                        if (slot.Relay)
                        {
                            Check(slot.Relay->Tick(Now));
                        }
                    }
                    if (complete())
                    {
                        return;
                    }
                    if (!Impaired)
                    {
                        PlatformProcess::SleepUntil(Now + 2ms);
                    }
                } while (Now - start < timeout + 5s);
                throw std::runtime_error(fmt::format("Cycle {} stalled during {}.", Cycle, phase));
            }

            void Join()
            {
                for (auto& slot : Slots)
                {
                    slot.ClientClose = slot.ServerClose = Reason::None;
                    if (!slot.ClientId)
                    {
                        Check(slot.Client.Connect(slot.Relay ? slot.Peer() : Server.GetLocalEndpoint()));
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
                            slot.Replicas.IsLocalOwner(slot.Owned) && (!Impaired || slot.LastRevision == Cycle - 1) &&
                            Server.GetStats(slot.ServerId).value().ReliableWindowUsed == 0;
                    });
                });
            }

            void TransferAndStream()
            {
                // Pass each object to the next connection, including any that just rejoined.
                auto next = Slots.back().Owned;
                for (auto& slot : Slots)
                {
                    std::swap(next, slot.Owned);
                    if (!Objects.SetOwner(slot.Owned, slot.ServerId))
                    {
                        throw std::runtime_error("Cannot transfer ownership.");
                    }
                }
                Check(Objects.SetState(Frame.front().Id, Revision{static_cast<uint32_t>(Cycle)}));

                auto nextFrame = Now;
                size_t sent = 0;
                PumpUntil("transfer and motion", [&]
                {
                    const auto error = Objects.Flush(Server);
                    if (error && error != std::errc::operation_would_block)
                    {
                        Check(error);
                    }
                    const auto moving = std::ranges::all_of(Slots, [&](const Slot& slot)
                    {
                        return slot.MotionCycle == static_cast<float>(Cycle) && slot.MotionFrame >= 4;
                    });
                    if (Now >= nextFrame && (sent < 6 || !moving))
                    {
                        ++sent;
                        Frame.front().Value.Position[0] = static_cast<float>(Cycle);
                        Frame.front().Value.Position[1] = static_cast<float>(sent);
                        const auto time = std::chrono::duration_cast<std::chrono::milliseconds>(Now.time_since_epoch());
                        Check(Objects.SendTransforms(Server, time, Frame, TransformQuantization{.PositionStep = 1}));
                        nextFrame = Now + 40ms;
                    }
                    return sent >= 6 && moving && !error && std::ranges::all_of(Slots, [&](const Slot& slot)
                    {
                        return slot.LastRevision == Cycle && Server.GetStats(slot.ServerId).value().ReliableWindowUsed == 0;
                    });
                });

                for (const auto& slot : Slots)
                {
                    for (const auto& peer : Slots)
                    {
                        const bool local = slot.ServerId == peer.ServerId;
                        if (slot.Replicas.IsLocalOwner(peer.Owned) != local ||
                            static_cast<bool>(Objects.ResolveOwned(peer.Owned, slot.ServerId)) != local)
                        {
                            throw std::runtime_error("Ownership diverged after transfer.");
                        }
                    }
                }
            }

            void Exchange()
            {
                if (Impaired)
                {
                    TransferAndStream();
                }
                else
                {
                    const auto time = std::chrono::milliseconds(Cycle);
                    Check(Objects.SendTransforms(Server, time, Frame, TransformQuantization{}));
                    PumpUntil("motion", [&]
                    {
                        return std::ranges::all_of(Slots, [&](const Slot& slot)
                        {
                            return slot.Replicas.LatestTransformTime() == time &&
                                slot.Replicas.SampleTransform(slot.Owned, time);
                        });
                    });
                }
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
                    if (slot.Relay)
                    {
                        const auto retries = Server.GetStats(slot.ServerId).value().ReliableRetransmissions +
                            slot.Client.GetStats().value().ReliableRetransmissions;
                        Retries += retries - slot.LastRetries;
                        slot.LastRetries = retries;
                    }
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
                            if (slot.Relay)
                            {
                                slot.LostBeforeClose = slot.Relay->GetStats().ClientToServer.Lost;
                            }
                            slot.ClientClose = Reason::Local;
                            slot.ServerClose = Reason::Remote;
                            Check(slot.Client.Disconnect());
                            DrainClient(slot);
                            ++ClientExits;
                        }
                        else
                        {
                            if (slot.Relay)
                            {
                                slot.LostBeforeClose = slot.Relay->GetStats().ServerToClient.Lost;
                            }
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

            void PrintImpairments() const
            {
                UdpLinkStats total{};
                for (const auto& slot : Slots)
                {
                    const auto stats = slot.Relay->GetStats();
                    for (const auto& link : {stats.ClientToServer, stats.ServerToClient})
                    {
                        if (link.QueueDrops)
                        {
                            throw std::runtime_error("Simulation queue overflow.");
                        }
                        total.Received += link.Received;
                        total.Lost += link.Lost;
                        total.Duplicated += link.Duplicated;
                        total.ExtraDelayed += link.ExtraDelayed;
                    }
                }
                fmt::print(",{},{},{},{},{},{}", total.Received, total.Lost, total.Duplicated,
                    total.ExtraDelayed, Retries, CloseTimeouts);
            }
        };
    }

    void RunChurn(Load load, size_t cycles, uint32_t seed)
    {
        Churn test(load, seed);
        const auto start = Clock::now();
        fmt::print("cycle,elapsed_s,joined,client_exits,server_exits,timeouts,created,destroyed,resident_bytes,handles{}\n",
            test.Impaired ? ",packets,lost,duplicated,extra_delayed,retries,close_timeouts" : "");
        for (test.Cycle = 1; test.Cycle <= cycles; ++test.Cycle)
        {
            test.Join();
            test.Exchange();
            test.Leave(cycles);
            const auto resources = SampleResources();
            fmt::print("{},{:.3f},{},{},{},{},{},{},{},{}", test.Cycle,
                std::chrono::duration<double>(Clock::now() - start).count(), test.Joined, test.ClientExits,
                test.ServerExits, test.Timeouts, test.Created, test.Destroyed, resources.ResidentBytes, resources.Handles);
            if (test.Impaired)
            {
                test.PrintImpairments();
            }
            fmt::print("\n");
            std::fflush(stdout);
        }
    }
}
