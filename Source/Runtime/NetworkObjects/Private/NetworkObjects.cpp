#include "NetworkObjects.h"
#include "ReplicaClock.h"
#include "TransformSnapshots.h"
#include "WeakPtr.h"
#include <limits>
#include <map>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace libe
{
    namespace
    {
        enum class Change : uint8_t
        {
            Ownership = 2,
            Remove,
            Field,
            Create = 8,
            CreateBatch = 12,
        };

        struct CreateBatch
        {
            struct Record
            {
                NetworkId Id;
                uint16_t TypeId;
                bool LocalOwner;
            };

            static constexpr uint16_t kMessageId = kNetworkObjectMessageId;
            static constexpr bool kReliable = true;
            static constexpr size_t kHeaderBytes = sizeof(kMessageId) + sizeof(Change) + sizeof(uint8_t) + sizeof(uint64_t);
            static constexpr size_t kRecordBytes = sizeof(NetworkId) + sizeof(uint16_t) + sizeof(uint8_t);
            static constexpr size_t kCapacity = (UdpSessionOptions::kMaxReliablePayload - kHeaderBytes) / kRecordBytes;
            static_assert(kCapacity <= std::numeric_limits<uint8_t>::max());

            uint64_t FirstGeneration = 0;
            uint8_t Count = 0;
            std::array<Record, kCapacity> Records;

            void Serialize(Archive& archive)
            {
                auto action = Count == 1 ? Change::Create : Change::CreateBatch;
                archive << action;
                if (action == Change::Create)
                {
                    // Keep the original single-create layout.
                    Count = 1;
                    auto& record = Records.front();
                    archive << record.Id << record.TypeId << FirstGeneration << record.LocalOwner;
                    return;
                }

                archive << Count << FirstGeneration;
                if (action != Change::CreateBatch || Count < 2 || Count > kCapacity)
                {
                    throw std::runtime_error("Invalid replica creation batch.");
                }
                for (auto& record : std::span(Records).first(Count))
                {
                    archive << record.Id << record.TypeId << record.LocalOwner;
                }
            }
        };

        struct ObjectMessage
        {
            static constexpr uint16_t kMessageId = kNetworkObjectMessageId;
            static constexpr bool kReliable = true;

            Change Action = {};
            NetworkId Id = NetworkId::Invalid;
            bool LocalOwner = false;
            uint16_t FieldId = 0;
            std::vector<std::byte> Body = {};

            void Serialize(Archive& archive)
            {
                archive << Action << Id;
                if (Action == Change::Ownership)
                {
                    archive << LocalOwner;
                }
                if (Action == Change::Field)
                {
                    archive << FieldId;
                    if (archive.IsLoading())
                    {
                        Body.resize(archive.GetRemainingBytes().value());
                    }
                    archive.SerializeBytes(Body);
                }
            }
        };

        using ObjectMessages = UdpMessages<ObjectMessage>;
        using CreateMessages = UdpMessages<CreateBatch>;
        using DormantMessages = UdpMessages<network::DormantTransform>;

        void RecordMessage(ReplicationMessageStats& stats, size_t bytes) noexcept
        {
            ++stats.Messages;
            stats.Bytes += bytes;
        }

        std::error_code QueuePacket(UdpServer& server, UdpConnectionId connection,
            std::span<const std::byte> bytes, ReplicationMessageStats& stats)
        {
            const auto error = server.SendReliable(connection, bytes);
            if (!error)
            {
                RecordMessage(stats, bytes.size());
            }
            return error;
        }

        template<class Message>
        std::error_code QueueMessage(UdpServer& server, UdpConnectionId connection,
            Message& message, ReplicationMessageStats& stats)
        {
            static_assert(Message::kReliable);
            return udp::SendMessageTo(message, [&](std::span<const std::byte> bytes)
            {
                return QueuePacket(server, connection, bytes, stats);
            });
        }

        bool IsObjectEvent(const UdpEvent& event)
        {
            return (event.Type == UdpEventType::Data || event.Type == UdpEventType::ReliableData) &&
                event.Payload.size() >= sizeof(uint16_t) &&
                event.Payload[0] == static_cast<std::byte>(kNetworkObjectMessageId >> 8) &&
                event.Payload[1] == static_cast<std::byte>(kNetworkObjectMessageId & 0xff);
        }

        // Each peer retains its last queued packet. Identical versions share immutable storage.
        using Packet = std::shared_ptr<const std::vector<std::byte>>;

        struct FieldKey
        {
            NetworkId Id = NetworkId::Invalid;
            // Zero is reserved for a pending reliable pose in a peer's queue.
            uint16_t FieldId = 0;

            auto operator<=>(const FieldKey&) const = default;
        };

        using Fields = std::map<FieldKey, Packet>;

        void EraseFields(Fields& fields, NetworkId id) noexcept
        {
            auto it = fields.lower_bound(FieldKey{.Id = id});
            while (it != fields.end() && it->first.Id == id)
            {
                it = fields.erase(it);
            }
        }

        struct ClientOwnership
        {
            bool Local;
            // Zero denotes a manual binding.
            uint64_t Generation;
            std::unique_ptr<network::TransformHistory> History = nullptr;
        };

        template<class OwnerType>
        struct Bindings
        {
            struct Entry
            {
                WeakPtr<Object> Target;
                // The weak reference keeps this local identity valid even after logical destruction.
                const ObjectReferencer* Identity;
                OwnerType Owner;
            };

            std::unordered_map<NetworkId, Entry> ById;
            std::unordered_map<const ObjectReferencer*, NetworkId> ByObject;

            bool Insert(NetworkId id, const SharedRef<Object>& object, OwnerType owner)
            {
                if (id == NetworkId::Invalid || !object)
                {
                    return false;
                }

                const auto* identity = object->GetReferencer();
                const auto [reverse, inserted] = ByObject.emplace(identity, id);
                if (!inserted)
                {
                    return false;
                }

                try
                {
                    if (ById.try_emplace(id, Entry
                    {
                        .Target = object,
                        .Identity = identity,
                        .Owner = std::move(owner),
                    }).second)
                    {
                        return true;
                    }
                }
                catch (...)
                {
                    ByObject.erase(reverse);
                    throw;
                }
                ByObject.erase(reverse);
                return false;
            }

            bool Erase(NetworkId id) noexcept
            {
                const auto it = ById.find(id);
                if (it == ById.end())
                {
                    return false;
                }
                ByObject.erase(it->second.Identity);
                ById.erase(it);
                return true;
            }

            NetworkId FindId(const SharedRef<const Object>& object) const noexcept
            {
                if (!object)
                {
                    return NetworkId::Invalid;
                }
                const auto it = ByObject.find(object->GetReferencer());
                return it == ByObject.end() ? NetworkId::Invalid : it->second;
            }

            Entry* FindLive(NetworkId id) noexcept
            {
                const auto it = ById.find(id);
                return it == ById.end() || it->second.Target.IsExpired() ? nullptr : &it->second;
            }

            SharedPtr<Object> Resolve(NetworkId id) const noexcept
            {
                const auto it = ById.find(id);
                return it == ById.end() ? nullptr : it->second.Target.Lock();
            }

            size_t PruneExpired() noexcept
            {
                return std::erase_if(ById, [&](const auto& pair)
                {
                    if (!pair.second.Target.IsExpired())
                    {
                        return false;
                    }
                    ByObject.erase(pair.second.Identity);
                    return true;
                });
            }
        };
    }

    struct ServerNetworkObjects::State : Bindings<UdpConnectionId>
    {
        struct Registration
        {
            uint16_t TypeId;
            NetworkRelevancy Relevancy;
            network::Milliseconds LastSleep{-1};
            std::unique_ptr<NetworkTransform> RestingPose = nullptr;
        };

        struct Replica
        {
            bool Local;
            uint32_t SkippedFrames = 0;
            uint64_t Generation;
        };

        struct Candidate
        {
            const NetworkTransform* Record;
            Replica* Target;
            uint32_t Weight;

            uint64_t Score() const noexcept
            {
                return (uint64_t{Target->SkippedFrames} + 1) * Weight;
            }
        };

        struct Peer
        {
            // The reliable stream owns retries once queued. Track the view after all queued changes.
            std::map<NetworkId, Replica> Known;
            std::unordered_set<NetworkId> Overrides;
            std::optional<size_t> TransformBudget;
            std::unordered_map<NetworkId, uint32_t> TransformPriorities;
            NetworkId NextCreate{1};
            uint64_t NextGeneration = 1;
            bool CheckExisting = false;
            Fields Queued;
            FieldKey Resume{};
            bool CheckFields = false;
            NetworkReplicationStats Stats;
            uint64_t DormantAtJoin;

            explicit Peer(uint64_t dormantAtJoin) noexcept
                : DormantAtJoin(dormantAtJoin)
            {
            }

            bool IsRelevant(NetworkId id, const Registration& registration) const noexcept
            {
                return (registration.Relevancy == NetworkRelevancy::All) != Overrides.contains(id);
            }

            uint32_t TransformPriority(NetworkId id) const noexcept
            {
                const auto it = TransformPriorities.find(id);
                return it == TransformPriorities.end() ? 1 : it->second;
            }

            void SelectTransforms(std::vector<Candidate>& candidates) const
            {
                const size_t limit = *TransformBudget;
                if (candidates.size() <= limit)
                {
                    return;
                }

                // Rank only under contention. Resolve ties independently of input and hash table order.
                const auto cutoff = candidates.begin() + limit;
                std::ranges::nth_element(candidates, cutoff, [](const Candidate& a, const Candidate& b)
                {
                    if (a.Score() != b.Score())
                    {
                        return a.Score() > b.Score();
                    }
                    if (a.Weight != b.Weight)
                    {
                        return a.Weight > b.Weight;
                    }
                    return a.Record->Id < b.Record->Id;
                });
                for (auto it = cutoff; it != candidates.end(); ++it)
                {
                    auto& skipped = it->Target->SkippedFrames;
                    if (skipped < std::numeric_limits<uint32_t>::max())
                    {
                        ++skipped;
                    }
                }

                // The decoder requires increasing IDs within each batch.
                candidates.erase(cutoff, candidates.end());
                std::ranges::sort(candidates, {}, [](const Candidate& candidate)
                {
                    return candidate.Record->Id;
                });
            }
        };

        std::unordered_map<UdpConnectionId, Peer> Connections;
        std::map<NetworkId, Registration> Replicated;
        Fields Current;
        std::chrono::milliseconds LastFrame{-1};
        // Dormancy is filtered globally, even on frames with no per-peer work.
        uint64_t DormantSkipped = 0;
        uint64_t NextId = 1;

        bool AllowsOwner(UdpConnectionId owner) const noexcept
        {
            return owner == 0 || Connections.contains(owner);
        }

        void Forget(NetworkId id) noexcept
        {
            EraseFields(Current, id);
            for (auto& [connection, peer] : Connections)
            {
                peer.Overrides.erase(id);
                peer.TransformPriorities.erase(id);
                if (peer.Known.contains(id))
                {
                    peer.CheckExisting = true;
                }
            }
        }

        void CollectDestroyed() noexcept
        {
            std::erase_if(Replicated, [&](const auto& pair)
            {
                if (FindLive(pair.first))
                {
                    return false;
                }
                Erase(pair.first);
                Forget(pair.first);
                return true;
            });
        }

        void ForEachTransform(Peer& peer, std::span<const NetworkTransform> ordered,
            std::vector<Candidate>& candidates, auto&& append) const
        {
            // Stream directly when the frame cannot exceed this peer's budget.
            const size_t upperBound = std::min(ordered.size(), peer.Known.size());
            const bool limited = peer.TransformBudget && *peer.TransformBudget < upperBound;
            if (limited)
            {
                candidates.clear();
                candidates.reserve(upperBound);
            }

            // A full reliable window can leave a hidden object in Known until its removal queues.
            size_t eligible = 0;
            auto record = ordered.begin();
            auto it = peer.Known.lower_bound(record->Id);
            while (it != peer.Known.end())
            {
                // Jump across runs of dormant or otherwise omitted replicas.
                if (it->first < record->Id)
                {
                    it = peer.Known.lower_bound(record->Id);
                    continue;
                }
                auto& [id, replica] = *it++;
                if (record->Id < id)
                {
                    record = std::ranges::lower_bound(record, ordered.end(), id, {}, &NetworkTransform::Id);
                    if (record == ordered.end())
                    {
                        break;
                    }
                }
                if (record->Id != id || (peer.CheckExisting && !peer.IsRelevant(id, Replicated.at(id))))
                {
                    continue;
                }
                ++eligible;
                if (limited)
                {
                    candidates.push_back(Candidate{&*record, &replica, peer.TransformPriority(id)});
                }
                else
                {
                    append(*record, replica);
                }
                if (++record == ordered.end())
                {
                    break;
                }
            }
            peer.Stats.SkippedOutsideView += ordered.size() - eligible;
            if (limited)
            {
                peer.SelectTransforms(candidates);
                peer.Stats.SkippedOverBudget += eligible - candidates.size();
                for (const auto& candidate : candidates)
                {
                    append(*candidate.Record, *candidate.Target);
                }
            }
        }

        std::error_code FlushFields(UdpServer& server, UdpConnectionId connection, Peer& peer) const
        {
            if (!peer.CheckFields)
            {
                return {};
            }

            // Resume at the blocked field and wrap once so frequently changed low IDs cannot starve later ones.
            auto it = peer.Queued.lower_bound(peer.Resume);
            for (size_t remaining = peer.Queued.size(); remaining != 0; --remaining)
            {
                if (it == peer.Queued.end())
                {
                    it = peer.Queued.begin();
                }
                const auto current = it++;
                auto& [key, queued] = *current;
                if (key.FieldId == 0)
                {
                    const auto& registration = Replicated.at(key.Id);
                    network::DormantTransform pose
                    {
                        .Record = *registration.RestingPose,
                        .Generation = peer.Known.at(key.Id).Generation,
                        .Time = registration.LastSleep,
                    };
                    if (const auto error = QueueMessage(server, connection, pose, peer.Stats.DormantQueued))
                    {
                        peer.Resume = key;
                        return error;
                    }
                    // A new generation will queue its own copy. No per-peer pose history is needed.
                    peer.Queued.erase(current);
                    continue;
                }
                const auto& packet = Current.at(key);
                if (queued == packet)
                {
                    continue;
                }
                // A field may have changed and reverted before this peer could queue it.
                if (!queued || *queued != *packet)
                {
                    if (const auto error = QueuePacket(server, connection, *packet, peer.Stats.FieldsQueued))
                    {
                        peer.Resume = key;
                        return error;
                    }
                }
                queued = packet;
            }
            peer.CheckFields = false;
            return {};
        }

        std::error_code QueueCreates(UdpServer& server, UdpConnectionId connection, Peer& peer, CreateBatch& batch) const
        {
            batch.FirstGeneration = peer.NextGeneration;
            if (const auto error = QueueMessage(server, connection, batch, peer.Stats.LifecycleQueued))
            {
                // Rebuild the whole unqueued batch from the current view on retry.
                peer.NextCreate = batch.Records.front().Id;
                return error;
            }

            for (const auto& record : std::span(batch.Records).first(batch.Count))
            {
                const auto id = record.Id;
                peer.Known.emplace_hint(peer.Known.end(), id, Replica
                {
                    .Local = record.LocalOwner,
                    .Generation = peer.NextGeneration++,
                });
                // A new generation starts with no queued values, including fields unchanged while hidden.
                if (Replicated.at(id).RestingPose)
                {
                    peer.Queued.try_emplace(FieldKey{.Id = id});
                    peer.CheckFields = true;
                }
                auto field = Current.lower_bound(FieldKey{.Id = id});
                while (field != Current.end() && field->first.Id == id)
                {
                    peer.Queued.try_emplace(field->first);
                    peer.CheckFields = true;
                    ++field;
                }
            }
            batch.Count = 0;
            return {};
        }

        std::error_code FlushPeer(UdpServer& server, UdpConnectionId connection, Peer& peer) const
        {
            if (peer.CheckExisting)
            {
                for (auto it = peer.Known.begin(); it != peer.Known.end();)
                {
                    const auto id = it->first;
                    const auto entry = Replicated.find(id);
                    const bool removed = entry == Replicated.end() || !peer.IsRelevant(id, entry->second);
                    const bool local = !removed && ById.at(id).Owner == connection;
                    if (!removed && local == it->second.Local)
                    {
                        ++it;
                        continue;
                    }

                    ObjectMessage change
                    {
                        .Action = removed ? Change::Remove : Change::Ownership,
                        .Id = id,
                        .LocalOwner = local,
                    };
                    if (const auto error = QueueMessage(server, connection, change, peer.Stats.LifecycleQueued))
                    {
                        return error;
                    }
                    if (removed)
                    {
                        EraseFields(peer.Queued, id);
                        it = peer.Known.erase(it);
                    }
                    else
                    {
                        it->second.Local = local;
                        ++it;
                    }
                }
                peer.CheckExisting = false;
            }

            // Re-entry can rewind the cursor below already queued IDs.
            CreateBatch batch;
            for (auto it = Replicated.lower_bound(peer.NextCreate); it != Replicated.end(); ++it)
            {
                const auto& [id, registration] = *it;
                if (!peer.IsRelevant(id, registration) || peer.Known.contains(id))
                {
                    continue;
                }
                if (peer.NextGeneration == 0 || batch.Count > std::numeric_limits<uint64_t>::max() - peer.NextGeneration)
                {
                    return std::make_error_code(std::errc::value_too_large);
                }
                batch.Records[batch.Count++] = CreateBatch::Record
                {
                    .Id = id,
                    .TypeId = registration.TypeId,
                    .LocalOwner = ById.at(id).Owner == connection,
                };
                if (batch.Count == CreateBatch::kCapacity)
                {
                    if (const auto error = QueueCreates(server, connection, peer, batch))
                    {
                        return error;
                    }
                }
            }
            if (batch.Count != 0)
            {
                if (const auto error = QueueCreates(server, connection, peer, batch))
                {
                    return error;
                }
            }
            peer.NextCreate = static_cast<NetworkId>(NextId);
            return FlushFields(server, connection, peer);
        }
    };

    ServerNetworkObjects::ServerNetworkObjects() : m_state(std::make_unique<State>())
    {
    }

    ServerNetworkObjects::~ServerNetworkObjects() noexcept = default;

    bool ServerNetworkObjects::AddConnection(UdpConnectionId connection)
    {
        return connection != 0 && m_state->Connections.try_emplace(connection, m_state->DormantSkipped).second;
    }

    bool ServerNetworkObjects::RemoveConnection(UdpConnectionId connection) noexcept
    {
        if (m_state->Connections.erase(connection) == 0)
        {
            return false;
        }

        for (auto& [id, entry] : m_state->ById)
        {
            if (entry.Owner == connection)
            {
                entry.Owner = 0;
            }
        }
        return true;
    }

    std::optional<NetworkReplicationStats> ServerNetworkObjects::GetStats(UdpConnectionId connection) const noexcept
    {
        const auto it = m_state->Connections.find(connection);
        if (it == m_state->Connections.end())
        {
            return std::nullopt;
        }
        auto stats = it->second.Stats;
        stats.SkippedDormant = m_state->DormantSkipped - it->second.DormantAtJoin;
        return stats;
    }

    NetworkId ServerNetworkObjects::Register(const SharedRef<Object>& object, UdpConnectionId owner)
    {
        const auto id = static_cast<NetworkId>(m_state->NextId);
        if (!m_state->AllowsOwner(owner) || !m_state->Insert(id, object, owner))
        {
            return NetworkId::Invalid;
        }

        // Unsigned wrap leaves the counter at Invalid, so even exhaustion cannot recycle an ID.
        ++m_state->NextId;
        return id;
    }

    NetworkId ServerNetworkObjects::RegisterReplicated(const SharedRef<Object>& object,
        uint16_t typeId, UdpConnectionId owner, NetworkRelevancy relevancy)
    {
        if (typeId == 0 || (relevancy != NetworkRelevancy::All && relevancy != NetworkRelevancy::Explicit))
        {
            return NetworkId::Invalid;
        }
        const auto id = Register(object, owner);
        if (id != NetworkId::Invalid)
        {
            try
            {
                m_state->Replicated.emplace_hint(m_state->Replicated.end(), id, State::Registration{typeId, relevancy});
            }
            catch (...)
            {
                m_state->Erase(id);
                throw;
            }
        }
        return id;
    }

    bool ServerNetworkObjects::SetRelevant(NetworkId id, UdpConnectionId connection, bool relevant)
    {
        const auto registration = m_state->Replicated.find(id);
        const auto recipient = m_state->Connections.find(connection);
        if (registration == m_state->Replicated.end() || recipient == m_state->Connections.end() ||
            !m_state->FindLive(id))
        {
            return false;
        }

        auto& peer = recipient->second;
        const bool defaultRelevant = registration->second.Relevancy == NetworkRelevancy::All;
        const bool changed = relevant == defaultRelevant
            ? peer.Overrides.erase(id) != 0
            : peer.Overrides.insert(id).second;
        if (changed)
        {
            if (relevant)
            {
                peer.NextCreate = std::min(peer.NextCreate, id);
            }
            else
            {
                peer.CheckExisting = true;
            }
        }
        return true;
    }

    std::error_code ServerNetworkObjects::StoreField(NetworkId id, uint16_t fieldId,
        const std::function<void(Archive&)>& serialize)
    {
        if (!m_state->Replicated.contains(id) || !m_state->FindLive(id))
        {
            return std::make_error_code(std::errc::invalid_argument);
        }

        // Encode once for all peers, directly into the remaining space after the field header.
        std::array<std::byte, UdpSessionOptions::kMaxReliablePayload> buffer;
        const auto size = udp::EncodeMessage(buffer, kNetworkObjectMessageId, [&](Archive& archive)
        {
            ObjectMessage header
            {
                .Action = Change::Field,
                .Id = id,
                .FieldId = fieldId,
            };
            header.Serialize(archive);
            serialize(archive);
        });
        if (size == 0)
        {
            return std::make_error_code(std::errc::message_size);
        }

        const FieldKey key{id, fieldId};
        const auto current = m_state->Current.find(key);
        if (current == m_state->Current.end() || !std::ranges::equal(*current->second, std::span(buffer).first(size)))
        {
            m_state->Current.insert_or_assign(key,
                std::make_shared<const std::vector<std::byte>>(buffer.data(), buffer.data() + size));
            for (auto& [connection, peer] : m_state->Connections)
            {
                if (peer.Known.contains(id))
                {
                    peer.Queued.try_emplace(key);
                    peer.CheckFields = true;
                }
            }
        }
        return {};
    }

    std::error_code ServerNetworkObjects::Flush(UdpServer& server)
    {
        m_state->CollectDestroyed();
        std::error_code result;
        for (auto& [connection, peer] : m_state->Connections)
        {
            const auto error = m_state->FlushPeer(server, connection, peer);
            if (error && (!result || result == std::errc::operation_would_block))
            {
                result = error;
            }
        }
        return result;
    }

    NetworkObjectResult ServerNetworkObjects::HandleTimeRequest(UdpServer& server, const UdpEvent& event,
        std::chrono::milliseconds serverTime) const
    {
        if (!IsObjectEvent(event))
        {
            return NetworkObjectResult::Ignored;
        }
        if (serverTime.count() < 0 || !m_state->Connections.contains(event.Id))
        {
            return NetworkObjectResult::Rejected;
        }
        return network::ReplicaClock::Reply(server, event, serverTime);
    }

    bool ServerNetworkObjects::SetTransformBudget(UdpConnectionId connection, std::optional<size_t> maxRecords) noexcept
    {
        const auto recipient = m_state->Connections.find(connection);
        if (recipient == m_state->Connections.end())
        {
            return false;
        }
        recipient->second.TransformBudget = maxRecords;
        return true;
    }

    bool ServerNetworkObjects::SetTransformPriority(NetworkId id, UdpConnectionId connection, uint32_t weight)
    {
        const auto recipient = m_state->Connections.find(connection);
        if (weight == 0 || recipient == m_state->Connections.end() ||
            !m_state->Replicated.contains(id) || !m_state->FindLive(id))
        {
            return false;
        }

        auto& priorities = recipient->second.TransformPriorities;
        if (weight == 1)
        {
            priorities.erase(id);
        }
        else
        {
            priorities.insert_or_assign(id, weight);
        }
        return true;
    }

    bool ServerNetworkObjects::SleepTransform(std::chrono::milliseconds serverTime, NetworkTransform snapshot)
    {
        const auto it = m_state->Replicated.find(snapshot.Id);
        if (it == m_state->Replicated.end() || !m_state->FindLive(snapshot.Id) || it->second.RestingPose ||
            serverTime <= m_state->LastFrame || serverTime <= it->second.LastSleep ||
            !network::TransformBatch::ValidateAndNormalize(std::span(&snapshot, 1)))
        {
            return false;
        }

        it->second.RestingPose = std::make_unique<NetworkTransform>(snapshot);
        it->second.LastSleep = serverTime;
        for (auto& [connection, peer] : m_state->Connections)
        {
            const auto known = peer.Known.find(snapshot.Id);
            if (known != peer.Known.end())
            {
                known->second.SkippedFrames = 0;
                peer.Queued.try_emplace(FieldKey{.Id = snapshot.Id});
                peer.CheckFields = true;
            }
        }
        return true;
    }

    bool ServerNetworkObjects::WakeTransform(NetworkId id) noexcept
    {
        const auto it = m_state->Replicated.find(id);
        if (it == m_state->Replicated.end() || !m_state->FindLive(id))
        {
            return false;
        }
        if (it->second.RestingPose)
        {
            it->second.RestingPose.reset();
            for (auto& [connection, peer] : m_state->Connections)
            {
                peer.Queued.erase(FieldKey{.Id = id});
            }
        }
        return true;
    }

    bool ServerNetworkObjects::IsTransformDormant(NetworkId id) const noexcept
    {
        const auto it = m_state->Replicated.find(id);
        return it != m_state->Replicated.end() && it->second.RestingPose && m_state->FindLive(id);
    }

    std::error_code ServerNetworkObjects::SendTransforms(UdpServer& server,
        std::chrono::milliseconds serverTime, std::span<const NetworkTransform> snapshots)
    {
        return SendTransformFrame(server, serverTime, snapshots, nullptr);
    }

    std::error_code ServerNetworkObjects::SendTransforms(UdpServer& server,
        std::chrono::milliseconds serverTime, std::span<const NetworkTransform> snapshots,
        TransformQuantization quantization)
    {
        if (!network::QuantizedBatch::ValidSteps(quantization))
        {
            return std::make_error_code(std::errc::invalid_argument);
        }
        return SendTransformFrame(server, serverTime, snapshots, &quantization);
    }

    std::error_code ServerNetworkObjects::SendTransformFrame(UdpServer& server,
        std::chrono::milliseconds serverTime, std::span<const NetworkTransform> snapshots,
        const TransformQuantization* quantization)
    {
        using Batch = network::TransformBatch;
        if (snapshots.empty())
        {
            return {};
        }
        if (serverTime <= m_state->LastFrame || snapshots.size() > m_state->Replicated.size())
        {
            return std::make_error_code(std::errc::invalid_argument);
        }

        // Validate the entire frame before sending to any peer.
        std::vector<NetworkTransform> ordered(snapshots.begin(), snapshots.end());
        if (!std::ranges::is_sorted(ordered, {}, &NetworkTransform::Id))
        {
            std::ranges::sort(ordered, {}, &NetworkTransform::Id);
        }
        if (!Batch::ValidateAndNormalize(ordered))
        {
            return std::make_error_code(std::errc::invalid_argument);
        }

        // Filter once before per-peer scheduling. A wake must advance past the reliable sample.
        auto active = ordered.begin();
        for (auto record = ordered.begin(); record != ordered.end(); ++record)
        {
            const auto it = m_state->Replicated.find(record->Id);
            if (it == m_state->Replicated.end() || !m_state->FindLive(record->Id))
            {
                return std::make_error_code(std::errc::invalid_argument);
            }
            if (it->second.RestingPose)
            {
                continue;
            }
            if (serverTime <= it->second.LastSleep)
            {
                return std::make_error_code(std::errc::invalid_argument);
            }
            if (active != record)
            {
                *active = *record;
            }
            ++active;
        }
        ordered.erase(active, ordered.end());
        m_state->LastFrame = serverTime;
        m_state->DormantSkipped += snapshots.size() - ordered.size();
        if (ordered.empty())
        {
            return {};
        }

        // Quantize once per active snapshot. Per-peer selection still sees one ordered frame.
        network::QuantizedBatch packed;
        std::vector<std::optional<network::QuantizedPose>> poses;
        if (quantization)
        {
            packed.Time = serverTime;
            packed.Steps = *quantization;
            poses.reserve(ordered.size());
            for (const auto& record : ordered)
            {
                poses.push_back(network::QuantizedPose::Pack(record.Value, *quantization));
            }
        }

        std::error_code result;
        std::array<std::byte, UdpSessionOptions::kMaxPayload> buffer;
        Batch batch;
        batch.Time = serverTime;
        std::vector<State::Candidate> candidates;
        for (auto& [connection, peer] : m_state->Connections)
        {
            auto& stats = peer.Stats;
            if (peer.TransformBudget == 0)
            {
                stats.SkippedPaused += ordered.size();
                continue;
            }

            auto send = [&]<class PacketBatch>(PacketBatch& outgoing)
            {
                const size_t size = outgoing.Encode(buffer);
                const size_t count = outgoing.Count;
                const size_t expected = PacketBatch::kHeaderBytes + count * PacketBatch::kRecordBytes;
                outgoing.Count = 0;
                const auto error = size == expected
                    ? server.Send(connection, std::span(buffer).first(size))
                    : std::make_error_code(std::errc::message_size);
                if (error)
                {
                    stats.FailedTransforms += count;
                    if (!result || result == std::errc::operation_would_block)
                    {
                        result = error;
                    }
                    return;
                }

                RecordMessage(stats.TransformBatchesSent, size);
                stats.TransformsSent += count;
                if constexpr (std::same_as<PacketBatch, network::QuantizedBatch>)
                {
                    stats.QuantizedTransforms += count;
                }
                else if (quantization)
                {
                    stats.FallbackTransforms += count;
                }
            };

            auto append = [&](const NetworkTransform& record, State::Replica& replica)
            {
                // A send attempt consumes a slot even when the socket drops the batch.
                replica.SkippedFrames = 0;
                if (quantization)
                {
                    const auto& pose = poses[&record - ordered.data()];
                    if (pose)
                    {
                        packed.Records[packed.Count++] = network::QuantizedBatch::Record
                        {
                            .Id = record.Id,
                            .Generation = replica.Generation,
                            .Continuity = record.Continuity,
                            .Pose = *pose,
                        };
                        if (packed.Count == network::QuantizedBatch::kCapacity)
                        {
                            send(packed);
                        }
                        return;
                    }
                }
                batch.Records[batch.Count] = record;
                batch.Generations[batch.Count] = replica.Generation;
                if (++batch.Count == Batch::kCapacity)
                {
                    send(batch);
                }
            };

            m_state->ForEachTransform(peer, ordered, candidates, append);
            if (packed.Count != 0)
            {
                send(packed);
            }
            if (batch.Count != 0)
            {
                send(batch);
            }
        }
        return result;
    }

    bool ServerNetworkObjects::Unregister(NetworkId id) noexcept
    {
        if (m_state->Replicated.erase(id) != 0)
        {
            m_state->Forget(id);
        }
        return m_state->Erase(id);
    }

    bool ServerNetworkObjects::SetOwner(NetworkId id, UdpConnectionId owner) noexcept
    {
        auto* entry = m_state->FindLive(id);
        if (!entry || !m_state->AllowsOwner(owner))
        {
            return false;
        }
        if (entry->Owner != owner && m_state->Replicated.contains(id))
        {
            for (auto& [connection, peer] : m_state->Connections)
            {
                if (connection == owner || connection == entry->Owner)
                {
                    peer.CheckExisting = true;
                }
            }
        }
        entry->Owner = owner;
        return true;
    }

    UdpConnectionId ServerNetworkObjects::GetOwner(NetworkId id) const noexcept
    {
        const auto* entry = m_state->FindLive(id);
        return entry ? entry->Owner : 0;
    }

    NetworkId ServerNetworkObjects::FindId(const SharedRef<const Object>& object) const noexcept
    {
        return m_state->FindId(object);
    }

    SharedPtr<Object> ServerNetworkObjects::Resolve(NetworkId id) const noexcept
    {
        return m_state->Resolve(id);
    }

    SharedPtr<Object> ServerNetworkObjects::ResolveOwned(NetworkId id, UdpConnectionId sender) const noexcept
    {
        const auto* entry = m_state->FindLive(id);
        if (!entry || sender == 0 || entry->Owner != sender)
        {
            return nullptr;
        }
        return entry->Target.Lock();
    }

    size_t ServerNetworkObjects::PruneExpired() noexcept
    {
        const auto removed = m_state->PruneExpired();
        if (removed != 0)
        {
            m_state->CollectDestroyed();
        }
        return removed;
    }

    struct ClientNetworkObjects::State : Bindings<ClientOwnership>
    {
        UdpConnectionId Connection = 0;
        uint64_t LastGeneration = 0;
        std::optional<std::chrono::milliseconds> LatestTime;
        network::ReplicaClock Clock;
        size_t MaxReplicas;

        explicit State(size_t maxReplicas) : MaxReplicas(maxReplicas)
        {
        }

        void RemoveReplica(NetworkId id, const DestroyReplica& destroy)
        {
            auto replica = Resolve(id);
            Erase(id);
            if (replica)
            {
                destroy(id, replica.AsRef());
            }
        }

        bool ApplyCreates(const CreateBatch& batch, const CreateReplica& create, const DestroyReplica& destroy)
        {
            // Validate the entire view change before calling an application factory.
            if (batch.FirstGeneration <= LastGeneration ||
                batch.Count - 1u > std::numeric_limits<uint64_t>::max() - batch.FirstGeneration ||
                ById.size() >= MaxReplicas || batch.Count > MaxReplicas - ById.size())
            {
                return false;
            }
            auto previous = NetworkId::Invalid;
            for (const auto& record : std::span(batch.Records).first(batch.Count))
            {
                if (record.Id <= previous || record.TypeId == 0 || ById.contains(record.Id))
                {
                    return false;
                }
                previous = record.Id;
            }

            for (size_t i = 0; i < batch.Count; ++i)
            {
                const auto& record = batch.Records[i];
                auto replica = create(record.Id, record.TypeId);
                ClientOwnership ownership
                {
                    .Local = record.LocalOwner,
                    .Generation = batch.FirstGeneration + i,
                };
                // A weak binding alone would expire when the factory result goes out of scope.
                if (!replica || replica.GetStrongCount() == 1 || !Insert(record.Id, replica.AsRef(), std::move(ownership)))
                {
                    while (i != 0)
                    {
                        RemoveReplica(batch.Records[--i].Id, destroy);
                    }
                    return false;
                }
            }
            LastGeneration = batch.FirstGeneration + (batch.Count - 1u);
            return true;
        }

        bool Apply(const ObjectMessage& message, const DestroyReplica& destroy, const ApplyField& apply)
        {
            const auto id = message.Id;
            const auto it = ById.find(id);
            if (it == ById.end() || it->second.Owner.Generation == 0)
            {
                return false;
            }
            if (message.Action == Change::Ownership && !it->second.Target.IsExpired())
            {
                it->second.Owner.Local = message.LocalOwner;
                return true;
            }
            if (message.Action == Change::Field)
            {
                auto replica = it->second.Target.Lock();
                return replica && apply && apply(id, replica.AsRef(), message.FieldId, message.Body);
            }
            if (message.Action == Change::Remove)
            {
                RemoveReplica(id, destroy);
                return true;
            }
            return false;
        }

        void ReceiveTransform(const NetworkTransform& record, uint64_t generation,
            network::Milliseconds time, bool dormant)
        {
            auto* entry = FindLive(record.Id);
            if (!entry || entry->Owner.Generation != generation)
            {
                return;
            }
            auto& history = entry->Owner.History;
            if (!history)
            {
                history = std::make_unique<network::TransformHistory>();
            }
            history->Push(time, record, dormant);
            if (!LatestTime || time > *LatestTime)
            {
                LatestTime = time;
            }
        }

        bool ReceiveTransforms(std::span<const std::byte> payload)
        {
            network::TransformBatch batch;
            if (!batch.Decode(payload))
            {
                return false;
            }

            for (size_t i = 0; i < batch.Count; ++i)
            {
                ReceiveTransform(batch.Records[i], batch.Generations[i], batch.Time, false);
            }
            return true;
        }

        void Disconnect(const DestroyReplica& destroy)
        {
            Connection = 0;
            LastGeneration = 0;
            LatestTime.reset();
            Clock = {};
            ByObject.clear();
            decltype(ById) detached;
            detached.swap(ById);
            for (const auto& [id, entry] : detached)
            {
                if (entry.Owner.Generation != 0)
                {
                    if (auto replica = entry.Target.Lock())
                    {
                        destroy(id, replica.AsRef());
                    }
                }
            }
        }
    };

    ClientNetworkObjects::ClientNetworkObjects() : ClientNetworkObjects(4096)
    {
    }

    ClientNetworkObjects::ClientNetworkObjects(size_t maxReplicas) : m_state(std::make_unique<State>(maxReplicas))
    {
    }

    ClientNetworkObjects::~ClientNetworkObjects() noexcept = default;

    NetworkObjectResult ClientNetworkObjects::Handle(const UdpEvent& event,
        const CreateReplica& create, const DestroyReplica& destroy)
    {
        return HandleEvent(event, create, destroy, {});
    }

    NetworkObjectResult ClientNetworkObjects::HandleEvent(const UdpEvent& event,
        const CreateReplica& create, const DestroyReplica& destroy, const ApplyField& apply)
    {
        using Result = NetworkObjectResult;
        if (event.Type == UdpEventType::Connected)
        {
            if (event.Id == 0 || m_state->Connection != 0)
            {
                return Result::Rejected;
            }
            m_state->Connection = event.Id;
            return Result::Applied;
        }
        if (event.Type == UdpEventType::Disconnected)
        {
            if (event.Id == 0 || event.Id != m_state->Connection)
            {
                return Result::Ignored;
            }
            m_state->Disconnect(destroy);
            return Result::Applied;
        }
        if (!IsObjectEvent(event))
        {
            return Result::Ignored;
        }
        if (event.Id == 0 || event.Id != m_state->Connection)
        {
            return Result::Rejected;
        }

        if (event.Type == UdpEventType::Data)
        {
            if (event.Payload.size() > sizeof(uint16_t) &&
                event.Payload[sizeof(uint16_t)] == static_cast<std::byte>(network::ReplicaClock::kReply))
            {
                return m_state->Clock.Receive(event) ? Result::Applied : Result::Rejected;
            }
            return m_state->ReceiveTransforms(event.Payload) ? Result::Applied : Result::Rejected;
        }

        if (event.Payload.size() <= sizeof(uint16_t))
        {
            return Result::Rejected;
        }
        const auto action = event.Payload[sizeof(uint16_t)];
        if (action == static_cast<std::byte>(network::DormantTransform::kAction))
        {
            const bool decoded = DormantMessages::Dispatch(event, [&](UdpConnectionId, const network::DormantTransform& pose)
            {
                m_state->ReceiveTransform(pose.Record, pose.Generation, pose.Time, true);
            });
            return decoded ? Result::Applied : Result::Rejected;
        }

        bool applied = false;
        if (action == static_cast<std::byte>(Change::Create) || action == static_cast<std::byte>(Change::CreateBatch))
        {
            const bool decoded = CreateMessages::Dispatch(event, [&](UdpConnectionId, const CreateBatch& batch)
            {
                applied = m_state->ApplyCreates(batch, create, destroy);
            });
            return decoded && applied ? Result::Applied : Result::Rejected;
        }
        const bool decoded = ObjectMessages::Dispatch(event, [&](UdpConnectionId, const ObjectMessage& message)
        {
            applied = m_state->Apply(message, destroy, apply);
        });
        return decoded && applied ? Result::Applied : Result::Rejected;
    }

    std::error_code ClientNetworkObjects::SyncTime(UdpClient& client, std::chrono::steady_clock::time_point now)
    {
        if (!m_state->Connection)
        {
            return std::make_error_code(std::errc::not_connected);
        }
        return m_state->Clock.Sync(client, now, m_state->LatestTime);
    }

    std::optional<std::chrono::milliseconds> ClientNetworkObjects::EstimatedServerTime(
        std::chrono::steady_clock::time_point now) const noexcept
    {
        return m_state->Clock.Estimate(now);
    }

    std::optional<std::chrono::milliseconds> ClientNetworkObjects::RenderTime(
        std::chrono::steady_clock::time_point now) noexcept
    {
        return m_state->Clock.Render(now);
    }

    std::optional<std::chrono::milliseconds> ClientNetworkObjects::LatestTransformTime() const noexcept
    {
        return m_state->LatestTime;
    }

    std::optional<Transformf> ClientNetworkObjects::SampleTransform(NetworkId id,
        std::chrono::milliseconds renderTime) const
    {
        const auto* entry = m_state->FindLive(id);
        if (!entry || !entry->Owner.History)
        {
            return std::nullopt;
        }
        return entry->Owner.History->Sample(renderTime);
    }

    bool ClientNetworkObjects::Bind(NetworkId id, const SharedRef<Object>& object, bool isLocalOwner)
    {
        return m_state->Insert(id, object, ClientOwnership
        {
            .Local = isLocalOwner,
            .Generation = 0,
        });
    }

    bool ClientNetworkObjects::Unbind(NetworkId id) noexcept
    {
        return m_state->Erase(id);
    }

    bool ClientNetworkObjects::SetLocalOwner(NetworkId id, bool isLocalOwner) noexcept
    {
        auto* entry = m_state->FindLive(id);
        if (!entry)
        {
            return false;
        }
        entry->Owner.Local = isLocalOwner;
        return true;
    }

    bool ClientNetworkObjects::IsLocalOwner(NetworkId id) const noexcept
    {
        const auto* entry = m_state->FindLive(id);
        return entry && entry->Owner.Local;
    }

    NetworkId ClientNetworkObjects::FindId(const SharedRef<const Object>& object) const noexcept
    {
        return m_state->FindId(object);
    }

    SharedPtr<Object> ClientNetworkObjects::Resolve(NetworkId id) const noexcept
    {
        return m_state->Resolve(id);
    }

    size_t ClientNetworkObjects::PruneExpired() noexcept
    {
        return m_state->PruneExpired();
    }

    void ClientNetworkObjects::Clear() noexcept
    {
        m_state->Connection = 0;
        m_state->LastGeneration = 0;
        m_state->LatestTime.reset();
        m_state->Clock = {};
        m_state->ByObject.clear();
        m_state->ById.clear();
    }
}
