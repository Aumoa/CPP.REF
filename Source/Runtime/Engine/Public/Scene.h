#pragma once

#include "NativeGameApi.h"
#include "AnimationClip.h"
#include "AssetRef.h"
#include "DataAsset.h"
#include "GameViewport.h"

#include "Actor.h"
#include "Material.h"
#include "SkeletalMesh.h"
#include "StaticMesh.h"
#include "SharedRef.h"
#include <concepts>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>
#include "Scene.generated.h"

namespace libe
{
    class AssetRegistry;
    class SceneSimulation;
    class Material;
    class StaticMesh;

    // Single-threaded native owner of a flat actor list.
    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class ENGINE_API Scene final : public Object
    {
        GENERATED_BODY()

        struct State;

    public:
        LIBEFUNCTION(Property)
        SharedPtr<GameViewport> GetGameViewport() noexcept;

        Scene();
        virtual ~Scene() noexcept override;
        Scene(const Scene&) = delete;
        Scene& operator=(const Scene&) = delete;
        Scene(Scene&&) = delete;
        Scene& operator=(Scene&&) = delete;

        SharedRef<Actor> CreateActor(const Type& type);

        LIBEFUNCTION()
        SharedRef<Actor> CreateNativeActor(const Type& type);

        LIBEFUNCTION()
        void AddActor(const SharedRef<Actor>& actor);
        // First live actor with the exact, case-sensitive name, including inactive actors.
        LIBEFUNCTION()
        SharedPtr<Actor> FindActorByName(const ScriptText& name);
        void AddActorAt(const SharedRef<Actor>& actor, std::size_t position);
        // Move a live member to a final index in ForEachActor order, without changing its parent.
        void MoveActorTo(const SharedRef<Actor>& actor, std::size_t position);

        template<class ActorType = Actor, class... Arguments>
            requires std::derived_from<ActorType, Actor> && std::constructible_from<ActorType, Arguments...>
        SharedRef<ActorType> CreateActor(Arguments&&... arguments)
        {
            const auto lifetime = BorrowLifetime();
            EnsureCanCreate();
            auto actor = MakeShared<ActorType>(std::forward<Arguments>(arguments)...);
            AddActor(actor);
            return actor;
        }

        bool ContainsActor(const SharedPtr<const Actor>& actor) const noexcept;
        std::size_t GetActorCount() const noexcept;
        // Logical deletion is immediate; physical destruction waits for outermost iteration.
        LIBEFUNCTION()
        bool DestroyActor(const SharedPtr<Actor>& actor) noexcept;
        LIBEFUNCTION()
        void Clear() noexcept;

        LIBEFUNCTION()
        void Tick(float deltaTime);
        bool HasTickableObjects() const;

        void BeginPlay();
        void EndPlay() noexcept;

        // Owner-thread delivery to active listeners in this Play session.
        template<class Event>
        std::size_t Publish(const Event& value)
        {
            const auto words = value.Encode();
            return PublishSceneEvent(Event::EventId, Event::Schema, std::as_bytes(std::span(words)));
        }

        // Counts simulation deltas from BeginPlay and returns zero outside Play.
        double GetPlayTimeSeconds() const noexcept;

        // Borrow the optional backend on the owner thread until this play session ends.
        SceneSimulation* GetSimulation() noexcept;
        void DispatchPointerPressed(const Vector3f& nearPoint, const Vector3f& farPoint);

        LIBEFUNCTION()
        SharedPtr<Actor> PickMesh(const Vector3f& nearPoint, const Vector3f& farPoint);
        SharedPtr<Actor> TraceMeshes(const Vector3f& origin, const Vector3f& ray, float& nearest);

        void SetAssets(std::shared_ptr<AssetRegistry> assets) noexcept;
        std::shared_ptr<AssetRegistry> GetAssets() const noexcept;
        LIBEFUNCTION()
        SharedRef<StaticMesh> LoadMesh(const ScriptText& guid) const;
        LIBEFUNCTION()
        SharedRef<SkeletalMesh> LoadSkeletalMesh(const ScriptText& guid) const;
        LIBEFUNCTION()
        SharedRef<AnimationClip> LoadAnimationClip(const ScriptText& guid) const;
        LIBEFUNCTION()
        SharedRef<Material> LoadMaterial(const ScriptText& guid) const;
        SharedRef<Material> LoadAsset(const AssetRef<Material>& reference) const;
        DataAsset LoadAsset(const AssetRef<DataAsset>& reference) const;
        std::shared_ptr<const ColorTexture> LoadColorTexture(const ScriptText& guid) const;

        template<class Visitor>
            requires std::invocable<Visitor&, Actor&>
        void ForEachActor(Visitor&& visitor)
        {
            const IterationScope iteration(*this);
            const auto snapshot = SnapshotActors();
            for (const auto& reference : snapshot)
            {
                if (auto* actor = reference.Get())
                {
                    std::invoke(visitor, *actor);
                }
            }
        }

        template<class Visitor>
            requires std::invocable<Visitor&, const Actor&>
        void ForEachActor(Visitor&& visitor) const
        {
            const IterationScope iteration(*this);
            const auto snapshot = SnapshotActors();
            for (const auto& reference : snapshot)
            {
                if (const auto* actor = reference.Get())
                {
                    std::invoke(visitor, *actor);
                }
            }
        }

        void SetGameViewport(const SharedPtr<GameViewport>& viewport) noexcept;

    private:
        WeakPtr<GameViewport> m_gameViewport;

        friend class Actor;
        void RegisterSceneEvent(Actor& actor, int id, int schema);
        std::size_t PublishSceneEvent(int id, int schema, std::span<const std::byte> payload);
        bool InvalidateActor(Actor& actor) noexcept;
        void MarkSubtreeForDestroy(uint32_t index) noexcept;
        void MarkAllRootsForDestroy() noexcept;
        bool TryBeginActorBorrow(const Actor& actor) const noexcept;
        void EndActorBorrow() const noexcept;

        class ENGINE_API IterationScope final
        {
        public:
            explicit IterationScope(const Scene& scene);
            ~IterationScope() noexcept;
            IterationScope(const IterationScope&) = delete;
            IterationScope& operator=(const IterationScope&) = delete;

        private:
            const Scene& m_scene;
            std::optional<ObjectBorrow<const Object>> m_lifetime;
        };

        void EnsureCanCreate() const;
        virtual void OnDestroy() noexcept override;
        std::vector<SharedPtr<Actor>> SnapshotActors() const;
        void ApplyActorOrder(std::span<const SharedPtr<Actor>> ordered) noexcept;
        void FlushPending() const noexcept;

        std::unique_ptr<State> m_state;
    };
    LIBE_END_HOST_API
}
