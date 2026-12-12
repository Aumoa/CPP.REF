#include "NetworkObjects.h"
#include "UdpMessages.h"
#include "WeakPtr.h"
#include <map>
#include <unordered_map>

namespace libe
{
    namespace
    {
        enum class Change : uint8_t
        {
            Create = 1,
            Ownership,
            Remove,
        };

        struct Lifecycle
        {
            static constexpr uint16_t kMessageId = kNetworkObjectMessageId;
            static constexpr bool kReliable = true;

            Change Action = {};
            NetworkId Id = NetworkId::Invalid;
            uint16_t TypeId = 0;
            bool LocalOwner = false;

            void Serialize(Archive& archive)
            {
                archive << Action << Id;
                if (Action == Change::Create)
                {
                    archive << TypeId;
                }
                if (Action == Change::Create || Action == Change::Ownership)
                {
                    archive << LocalOwner;
                }
            }
        };

        using LifecycleMessages = UdpMessages<Lifecycle>;

        struct ClientOwnership
        {
            bool Local;
            bool Replicated;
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
                        .Owner = owner,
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
        struct Peer
        {
            // The reliable stream owns retries once queued. Track the view after all queued changes.
            std::map<NetworkId, bool> Known;
            bool CheckExisting = false;
        };

        std::unordered_map<UdpConnectionId, Peer> Connections;
        std::map<NetworkId, uint16_t> Replicated;
        uint64_t NextId = 1;

        bool AllowsOwner(UdpConnectionId owner) const noexcept
        {
            return owner == 0 || Connections.contains(owner);
        }

        void Changed() noexcept
        {
            for (auto& [connection, peer] : Connections)
            {
                peer.CheckExisting = true;
            }
        }

        void CollectDestroyed() noexcept
        {
            const auto removed = std::erase_if(Replicated, [&](const auto& pair)
            {
                if (FindLive(pair.first))
                {
                    return false;
                }
                Erase(pair.first);
                return true;
            });
            if (removed != 0)
            {
                Changed();
            }
        }

        std::error_code FlushPeer(UdpServer& server, UdpConnectionId connection, Peer& peer) const
        {
            if (peer.CheckExisting)
            {
                for (auto it = peer.Known.begin(); it != peer.Known.end();)
                {
                    const auto id = it->first;
                    const auto entry = ById.find(id);
                    const bool removed = entry == ById.end();
                    const bool local = !removed && entry->second.Owner == connection;
                    if (!removed && local == it->second)
                    {
                        ++it;
                        continue;
                    }

                    const Lifecycle change
                    {
                        .Action = removed ? Change::Remove : Change::Ownership,
                        .Id = id,
                        .LocalOwner = local,
                    };
                    if (const auto error = LifecycleMessages::Send(server, connection, change))
                    {
                        return error;
                    }
                    if (removed)
                    {
                        it = peer.Known.erase(it);
                    }
                    else
                    {
                        it->second = local;
                        ++it;
                    }
                }
                peer.CheckExisting = false;
            }

            // Monotonic IDs let late joiners and existing peers share the same resumable traversal.
            const auto last = peer.Known.empty() ? NetworkId::Invalid : peer.Known.rbegin()->first;
            for (auto it = Replicated.upper_bound(last); it != Replicated.end(); ++it)
            {
                const auto [id, typeId] = *it;
                const bool local = ById.at(id).Owner == connection;
                const Lifecycle create
                {
                    .Action = Change::Create,
                    .Id = id,
                    .TypeId = typeId,
                    .LocalOwner = local,
                };
                if (const auto error = LifecycleMessages::Send(server, connection, create))
                {
                    return error;
                }
                peer.Known.emplace_hint(peer.Known.end(), id, local);
            }
            return {};
        }
    };

    ServerNetworkObjects::ServerNetworkObjects() : m_state(std::make_unique<State>())
    {
    }

    ServerNetworkObjects::~ServerNetworkObjects() noexcept = default;

    bool ServerNetworkObjects::AddConnection(UdpConnectionId connection)
    {
        return connection != 0 && m_state->Connections.try_emplace(connection).second;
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
        uint16_t typeId, UdpConnectionId owner)
    {
        if (typeId == 0)
        {
            return NetworkId::Invalid;
        }
        const auto id = Register(object, owner);
        if (id != NetworkId::Invalid)
        {
            try
            {
                m_state->Replicated.emplace_hint(m_state->Replicated.end(), id, typeId);
            }
            catch (...)
            {
                m_state->Erase(id);
                throw;
            }
        }
        return id;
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

    bool ServerNetworkObjects::Unregister(NetworkId id) noexcept
    {
        if (m_state->Replicated.erase(id) != 0)
        {
            m_state->Changed();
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
            m_state->Changed();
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
        NetworkId LastCreated = NetworkId::Invalid;
        size_t MaxReplicas;

        explicit State(size_t maxReplicas) : MaxReplicas(maxReplicas)
        {
        }

        bool Apply(const Lifecycle& message, const CreateReplica& create, const DestroyReplica& destroy)
        {
            const auto id = message.Id;
            if (message.Action == Change::Create)
            {
                if (id <= LastCreated || message.TypeId == 0 || ById.contains(id) || ById.size() >= MaxReplicas)
                {
                    return false;
                }

                auto replica = create(id, message.TypeId);
                // The returned handle is temporary. A weak binding alone would expire on return.
                if (!replica || replica.GetStrongCount() == 1)
                {
                    return false;
                }
                const ClientOwnership ownership
                {
                    .Local = message.LocalOwner,
                    .Replicated = true,
                };
                if (!Insert(id, replica.AsRef(), ownership))
                {
                    return false;
                }
                LastCreated = id;
                return true;
            }

            const auto it = ById.find(id);
            if (it == ById.end() || !it->second.Owner.Replicated)
            {
                return false;
            }
            if (message.Action == Change::Ownership && !it->second.Target.IsExpired())
            {
                it->second.Owner.Local = message.LocalOwner;
                return true;
            }
            if (message.Action == Change::Remove)
            {
                auto replica = it->second.Target.Lock();
                Erase(id);
                if (replica)
                {
                    destroy(id, replica.AsRef());
                }
                return true;
            }
            return false;
        }

        void Disconnect(const DestroyReplica& destroy)
        {
            Connection = 0;
            LastCreated = NetworkId::Invalid;
            ByObject.clear();
            decltype(ById) detached;
            detached.swap(ById);
            for (const auto& [id, entry] : detached)
            {
                if (entry.Owner.Replicated)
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
        if ((event.Type != UdpEventType::Data && event.Type != UdpEventType::ReliableData) ||
            event.Payload.size() < sizeof(uint16_t) ||
            event.Payload[0] != static_cast<std::byte>(kNetworkObjectMessageId >> 8) ||
            event.Payload[1] != static_cast<std::byte>(kNetworkObjectMessageId & 0xff))
        {
            return Result::Ignored;
        }
        if (event.Id == 0 || event.Id != m_state->Connection)
        {
            return Result::Rejected;
        }

        bool applied = false;
        const bool decoded = LifecycleMessages::Dispatch(event, [&](UdpConnectionId, const Lifecycle& message)
        {
            applied = m_state->Apply(message, create, destroy);
        });
        return decoded && applied ? Result::Applied : Result::Rejected;
    }

    bool ClientNetworkObjects::Bind(NetworkId id, const SharedRef<Object>& object, bool isLocalOwner)
    {
        return m_state->Insert(id, object, ClientOwnership
        {
            .Local = isLocalOwner,
            .Replicated = false,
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
        m_state->LastCreated = NetworkId::Invalid;
        m_state->ByObject.clear();
        m_state->ById.clear();
    }
}
