#include "NetworkObjects.h"
#include "WeakPtr.h"
#include <unordered_map>
#include <unordered_set>

namespace libe
{
    namespace
    {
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
        std::unordered_set<UdpConnectionId> Connections;
        uint64_t NextId = 1;

        bool AllowsOwner(UdpConnectionId owner) const noexcept
        {
            return owner == 0 || Connections.contains(owner);
        }
    };

    ServerNetworkObjects::ServerNetworkObjects() : m_state(std::make_unique<State>())
    {
    }

    ServerNetworkObjects::~ServerNetworkObjects() noexcept = default;

    bool ServerNetworkObjects::AddConnection(UdpConnectionId connection)
    {
        return connection != 0 && m_state->Connections.insert(connection).second;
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

    bool ServerNetworkObjects::Unregister(NetworkId id) noexcept
    {
        return m_state->Erase(id);
    }

    bool ServerNetworkObjects::SetOwner(NetworkId id, UdpConnectionId owner) noexcept
    {
        auto* entry = m_state->FindLive(id);
        if (!entry || !m_state->AllowsOwner(owner))
        {
            return false;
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
        return m_state->PruneExpired();
    }

    struct ClientNetworkObjects::State : Bindings<bool>
    {
    };

    ClientNetworkObjects::ClientNetworkObjects() : m_state(std::make_unique<State>())
    {
    }

    ClientNetworkObjects::~ClientNetworkObjects() noexcept = default;

    bool ClientNetworkObjects::Bind(NetworkId id, const SharedRef<Object>& object, bool isLocalOwner)
    {
        return m_state->Insert(id, object, isLocalOwner);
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
        entry->Owner = isLocalOwner;
        return true;
    }

    bool ClientNetworkObjects::IsLocalOwner(NetworkId id) const noexcept
    {
        const auto* entry = m_state->FindLive(id);
        return entry && entry->Owner;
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
        m_state->ByObject.clear();
        m_state->ById.clear();
    }
}
