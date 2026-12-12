#pragma once

#include "SharedRef.h"
#include "Transform.h"
#include "UdpMessages.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <functional>
#include <optional>

namespace libe
{
    // Scoped to one server registry. Archive serializes the fixed-width underlying value.
    enum class NetworkId : uint64_t
    {
        Invalid = 0,
    };

    // Reserve server-to-client for replication and client-to-server when enabling time probes.
    inline constexpr uint16_t kNetworkObjectMessageId = 0xffff;

    enum class NetworkObjectResult
    {
        Ignored,
        Applied,
        Rejected,
    };

    enum class NetworkRelevancy
    {
        All,
        Explicit,
    };

    struct NetworkTransform
    {
        NetworkId Id = NetworkId::Invalid;
        Transformf Value{};
        // Change on teleport and keep the new value in subsequent snapshots.
        uint32_t Continuity = 0;
    };

    // Positive finite steps in the application's coordinate and scale units.
    struct TransformQuantization
    {
        float PositionStep = 0.01f;
        float ScaleStep = 0.001f;
    };

    // Encoded payloads including message IDs, excluding UDP session framing.
    struct ReplicationMessageStats
    {
        uint64_t Messages = 0;
        uint64_t Bytes = 0;
    };

    struct NetworkReplicationStats
    {
        // Reliable payloads counted once when accepted into the send window.
        ReplicationMessageStats LifecycleQueued;
        ReplicationMessageStats FieldsQueued;
        ReplicationMessageStats DormantQueued;

        // Ordinary batches accepted by the socket. Quantized and fallback counts are subsets.
        ReplicationMessageStats TransformBatchesSent;
        uint64_t TransformsSent = 0;
        uint64_t QuantizedTransforms = 0;
        uint64_t FallbackTransforms = 0;

        // Each omitted input record is attributed to the first applicable stage.
        uint64_t SkippedDormant = 0;
        uint64_t SkippedPaused = 0;
        uint64_t SkippedOutsideView = 0;
        uint64_t SkippedOverBudget = 0;
        uint64_t FailedTransforms = 0;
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
        // Cumulative for one AddConnection to RemoveConnection interval.
        [[nodiscard]] LIBE_GAME_API std::optional<NetworkReplicationStats> GetStats(UdpConnectionId connection) const noexcept;

        // Owner zero means no client. Invalid IDs are never issued and signal registration failure.
        [[nodiscard]] LIBE_GAME_API NetworkId Register(const SharedRef<Object>& object, UdpConnectionId owner = 0);
        // A nonzero application type selects the client factory. Register alone stays local.
        [[nodiscard]] LIBE_GAME_API NetworkId RegisterReplicated(const SharedRef<Object>& object,
            uint16_t typeId, UdpConnectionId owner = 0, NetworkRelevancy relevancy = NetworkRelevancy::All);

        // Change one connected peer's view on the next Flush. Ownership is independent of relevancy.
        LIBE_GAME_API bool SetRelevant(NetworkId id, UdpConnectionId connection, bool relevant);

        // Save a field for current and future relevant peers. The previous value survives a failed write.
        template<class Field>
        [[nodiscard]] std::error_code SetState(NetworkId id, Field value)
        {
            static_assert(std::same_as<decltype(Field::kFieldId), const uint16_t> && Field::kFieldId != 0);
            return StoreField(id, Field::kFieldId, [&](Archive& archive)
            {
                value.Serialize(archive);
            });
        }

        // Queue lifecycle changes and current fields. Retry on the next tick if a window fills.
        [[nodiscard]] LIBE_GAME_API std::error_code Flush(UdpServer& server);

        // Maximum records per SendTransforms call for this peer. Zero pauses movement, nullopt removes the cap.
        LIBE_GAME_API bool SetTransformBudget(UdpConnectionId connection, std::optional<size_t> maxRecords) noexcept;
        // Positive weight for this peer, independent of relevancy. One restores the default.
        LIBE_GAME_API bool SetTransformPriority(NetworkId id, UdpConnectionId connection, uint32_t weight);

        // Before Flush, save a final pose for reliable delivery to current and future relevant peers.
        // Wake before streaming a newer pose. Fields, ownership and lifetime remain independent.
        [[nodiscard]] LIBE_GAME_API bool SleepTransform(std::chrono::milliseconds serverTime, NetworkTransform snapshot);
        LIBE_GAME_API bool WakeTransform(NetworkId id) noexcept;
        [[nodiscard]] LIBE_GAME_API bool IsTransformDormant(NetworkId id) const noexcept;

        // After Flush, send one frame at a strictly increasing simulation time. No retries or retained values.
        [[nodiscard]] LIBE_GAME_API std::error_code SendTransforms(UdpServer& server,
            std::chrono::milliseconds serverTime, std::span<const NetworkTransform> snapshots);
        // Quantize ordinary motion only. Out-of-range poses use the full-precision format.
        [[nodiscard]] LIBE_GAME_API std::error_code SendTransforms(UdpServer& server,
            std::chrono::milliseconds serverTime, std::span<const NetworkTransform> snapshots,
            TransformQuantization quantization);

        // Pass server events before application dispatch. Use the same time base as SendTransforms.
        [[nodiscard]] LIBE_GAME_API NetworkObjectResult HandleTimeRequest(UdpServer& server,
            const UdpEvent& event, std::chrono::milliseconds serverTime) const;

        LIBE_GAME_API bool Unregister(NetworkId id) noexcept;
        LIBE_GAME_API bool SetOwner(NetworkId id, UdpConnectionId owner) noexcept;
        [[nodiscard]] LIBE_GAME_API UdpConnectionId GetOwner(NetworkId id) const noexcept;
        [[nodiscard]] LIBE_GAME_API NetworkId FindId(const SharedRef<const Object>& object) const noexcept;
        [[nodiscard]] LIBE_GAME_API SharedPtr<Object> Resolve(NetworkId id) const noexcept;

        // Use the sending connection from the session event, never an ID supplied by the remote message.
        [[nodiscard]] LIBE_GAME_API SharedPtr<Object> ResolveOwned(NetworkId id, UdpConnectionId sender) const noexcept;
        LIBE_GAME_API size_t PruneExpired() noexcept;

    private:
        std::error_code SendTransformFrame(UdpServer& server, std::chrono::milliseconds serverTime,
            std::span<const NetworkTransform> snapshots, const TransformQuantization* quantization);
        LIBE_GAME_API std::error_code StoreField(NetworkId id, uint16_t fieldId,
            const std::function<void(Archive&)>& serialize);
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

        // Accept only the listed fields. Apply returns true after validating and applying the value.
        template<class... Fields, class Apply> requires (sizeof...(Fields) > 0)
        [[nodiscard]] NetworkObjectResult Handle(const UdpEvent& event,
            const CreateReplica& create, const DestroyReplica& destroy, Apply&& apply)
        {
            static_assert(((std::same_as<decltype(Fields::kFieldId), const uint16_t> && Fields::kFieldId != 0) && ...));
            static_assert([]
            {
                std::array ids = {Fields::kFieldId...};
                std::ranges::sort(ids);
                return std::ranges::adjacent_find(ids) == ids.end();
            }(), "Replicated field IDs must be unique.");

            return HandleEvent(event, create, destroy, [&](NetworkId id, const SharedRef<Object>& object,
                uint16_t fieldId, std::span<const std::byte> body)
            {
                return ((fieldId == Fields::kFieldId && Deliver<Fields>(id, object, body, apply)) || ...);
            });
        }

        // Optional. After draining events, advance once per frame with the same now as client.Tick(now).
        [[nodiscard]] LIBE_GAME_API std::error_code SyncTime(UdpClient& client,
            std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
        [[nodiscard]] LIBE_GAME_API std::optional<std::chrono::milliseconds> EstimatedServerTime(
            std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now()) const noexcept;
        // One nondecreasing, delayed playback time for all replicas. Requires SyncTime and a transform.
        [[nodiscard]] LIBE_GAME_API std::optional<std::chrono::milliseconds> RenderTime(
            std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now()) noexcept;

        // Sample in server time. Hold endpoints outside the buffered range. Empty until a live replica has data.
        [[nodiscard]] LIBE_GAME_API std::optional<std::chrono::milliseconds> LatestTransformTime() const noexcept;
        [[nodiscard]] LIBE_GAME_API std::optional<Transformf> SampleTransform(NetworkId id,
            std::chrono::milliseconds renderTime) const;

        [[nodiscard]] LIBE_GAME_API bool Bind(NetworkId id, const SharedRef<Object>& object, bool isLocalOwner);
        LIBE_GAME_API bool Unbind(NetworkId id) noexcept;
        LIBE_GAME_API bool SetLocalOwner(NetworkId id, bool isLocalOwner) noexcept;
        [[nodiscard]] LIBE_GAME_API bool IsLocalOwner(NetworkId id) const noexcept;
        [[nodiscard]] LIBE_GAME_API NetworkId FindId(const SharedRef<const Object>& object) const noexcept;
        [[nodiscard]] LIBE_GAME_API SharedPtr<Object> Resolve(NetworkId id) const noexcept;
        LIBE_GAME_API size_t PruneExpired() noexcept;
        LIBE_GAME_API void Clear() noexcept;

    private:
        using ApplyField = std::function<bool(NetworkId, const SharedRef<Object>&, uint16_t,
            std::span<const std::byte>)>;
        LIBE_GAME_API NetworkObjectResult HandleEvent(const UdpEvent& event,
            const CreateReplica& create, const DestroyReplica& destroy, const ApplyField& apply);

        template<class Field, class Apply>
        static bool Deliver(NetworkId id, const SharedRef<Object>& object, std::span<const std::byte> body, Apply& apply)
        {
            Field value{};
            if (!udp::DecodeMessage(body, [&](Archive& archive)
            {
                value.Serialize(archive);
            }))
            {
                return false;
            }
            return std::invoke(apply, id, object, std::move(value));
        }

        struct State;
        std::unique_ptr<State> m_state;
    };
}
