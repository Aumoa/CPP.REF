#pragma once

#include "SharedRef.h"
#include "UdpSession.h"
#include <functional>

namespace libe
{
    // Scoped to one server registry. Archive serializes the fixed-width underlying value.
    enum class NetworkId : uint64_t
    {
        Invalid = 0,
    };

    // Reserve this server-to-client UdpMessages ID only when lifecycle synchronization is enabled.
    inline constexpr uint16_t kNetworkObjectMessageId = 0xffff;

    enum class NetworkObjectResult
    {
        Ignored,
        Applied,
        Rejected,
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
        // A nonzero application type selects the client factory. Register alone stays local.
        [[nodiscard]] LIBE_GAME_API NetworkId RegisterReplicated(const SharedRef<Object>& object,
            uint16_t typeId, UdpConnectionId owner = 0);
        // Queue current lifecycle changes for all connections. Retry on the next tick if a window fills.
        [[nodiscard]] LIBE_GAME_API std::error_code Flush(UdpServer& server);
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
        using CreateReplica = std::function<SharedPtr<Object>(NetworkId, uint16_t typeId)>;
        using DestroyReplica = std::function<void(NetworkId, const SharedRef<Object>&)>;

        LIBE_GAME_API ClientNetworkObjects();
        LIBE_GAME_API explicit ClientNetworkObjects(size_t maxReplicas);
        LIBE_GAME_API ~ClientNetworkObjects() noexcept;
        ClientNetworkObjects(const ClientNetworkObjects&) = delete;
        ClientNetworkObjects& operator=(const ClientNetworkObjects&) = delete;

        // Feed client events in order. Callbacks run synchronously and the application retains each replica.
        [[nodiscard]] LIBE_GAME_API NetworkObjectResult Handle(const UdpEvent& event,
            const CreateReplica& create, const DestroyReplica& destroy);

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
