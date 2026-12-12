#pragma once

#include "SharedRef.h"
#include "UdpSession.h"

namespace libe
{
    // Scoped to one server registry. Archive serializes the fixed-width underlying value.
    enum class NetworkId : uint64_t
    {
        Invalid = 0,
    };

    // One authority per simulation. Registrations are weak and confined to the Object owner thread.
    class ServerNetworkObjects final
    {
    public:
        LIBE_GAME_API ServerNetworkObjects();
        LIBE_GAME_API ~ServerNetworkObjects() noexcept;
        ServerNetworkObjects(const ServerNetworkObjects&) = delete;
        ServerNetworkObjects& operator=(const ServerNetworkObjects&) = delete;

        // Feed Connected and Disconnected in event order. Removal revokes ownership without destroying objects.
        LIBE_GAME_API bool AddConnection(UdpConnectionId connection);
        LIBE_GAME_API bool RemoveConnection(UdpConnectionId connection) noexcept;

        // Owner zero means no client. Invalid IDs are never issued and signal registration failure.
        [[nodiscard]] LIBE_GAME_API NetworkId Register(const SharedRef<Object>& object, UdpConnectionId owner = 0);
        LIBE_GAME_API bool Unregister(NetworkId id) noexcept;
        LIBE_GAME_API bool SetOwner(NetworkId id, UdpConnectionId owner) noexcept;
        [[nodiscard]] LIBE_GAME_API UdpConnectionId GetOwner(NetworkId id) const noexcept;
        [[nodiscard]] LIBE_GAME_API NetworkId FindId(const SharedRef<const Object>& object) const noexcept;
        [[nodiscard]] LIBE_GAME_API SharedPtr<Object> Resolve(NetworkId id) const noexcept;

        // Use the sending connection from the session event, never an ID supplied by the remote message.
        [[nodiscard]] LIBE_GAME_API SharedPtr<Object> ResolveOwned(NetworkId id, UdpConnectionId sender) const noexcept;
        LIBE_GAME_API size_t PruneExpired() noexcept;

    private:
        struct State;
        std::unique_ptr<State> m_state;
    };

    // A per-session local view. Only bind identities and apply ownership changes received from the server.
    class ClientNetworkObjects final
    {
    public:
        LIBE_GAME_API ClientNetworkObjects();
        LIBE_GAME_API ~ClientNetworkObjects() noexcept;
        ClientNetworkObjects(const ClientNetworkObjects&) = delete;
        ClientNetworkObjects& operator=(const ClientNetworkObjects&) = delete;

        [[nodiscard]] LIBE_GAME_API bool Bind(NetworkId id, const SharedRef<Object>& object, bool isLocalOwner);
        LIBE_GAME_API bool Unbind(NetworkId id) noexcept;
        LIBE_GAME_API bool SetLocalOwner(NetworkId id, bool isLocalOwner) noexcept;
        [[nodiscard]] LIBE_GAME_API bool IsLocalOwner(NetworkId id) const noexcept;
        [[nodiscard]] LIBE_GAME_API NetworkId FindId(const SharedRef<const Object>& object) const noexcept;
        [[nodiscard]] LIBE_GAME_API SharedPtr<Object> Resolve(NetworkId id) const noexcept;
        LIBE_GAME_API size_t PruneExpired() noexcept;
        LIBE_GAME_API void Clear() noexcept;

    private:
        struct State;
        std::unique_ptr<State> m_state;
    };
}
