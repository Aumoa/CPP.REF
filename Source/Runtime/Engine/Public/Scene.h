#pragma once

#include "Actor.h"
#include "SharedPtr.h"
#include <concepts>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>
#include "Scene.generated.h"

namespace libe
{
    // Single-threaded native owner. No serialization or hierarchy yet.
    LIBECLASS()
    class Scene final : public Object
    {
        LIBEGBODY()

        struct State;

    public:
        Scene();
        virtual ~Scene() noexcept override;
        Scene(const Scene&) = delete;
        Scene& operator=(const Scene&) = delete;
        Scene(Scene&&) = delete;
        Scene& operator=(Scene&&) = delete;

        template<class ActorType = Actor, class... Arguments>
            requires std::derived_from<ActorType, Actor> && std::constructible_from<ActorType, Arguments...>
        ActorHandle CreateActor(Arguments&&... arguments)
        {
            const auto lifetime = BorrowLifetime();
            EnsureCanCreate();
            return AddActor(MakeShared<ActorType>(std::forward<Arguments>(arguments)...));
        }

        template<class Self>
        auto FindActor(this Self& self, ActorHandle handle) noexcept
        {
            Actor* actor = FindActorInState(self.m_state.get(), handle);

            if constexpr (std::is_const_v<Self>)
            {
                return static_cast<const Actor*>(actor);
            }
            else
            {
                return actor;
            }
        }
        SharedPtr<Actor> GetActorReference(ActorHandle handle) noexcept;
        SharedPtr<const Actor> GetActorReference(ActorHandle handle) const noexcept;
        bool IsAlive(ActorHandle handle) const noexcept;
        std::size_t GetActorCount() const noexcept;
        // Logical deletion is immediate; physical destruction waits for outermost iteration.
        bool DestroyActor(ActorHandle handle) noexcept;
        void Clear() noexcept;

        void Tick(float deltaTime);
        bool HasTickableObjects() const;

        template<class Visitor>
            requires std::invocable<Visitor&, Actor&>
        void ForEachActor(Visitor&& visitor)
        {
            const IterationScope iteration(*this);
            const auto snapshot = SnapshotActors();
            for (auto handle : snapshot)
            {
                if (auto* actor = FindActor(handle))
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
            for (auto handle : snapshot)
            {
                if (const auto* actor = FindActor(handle))
                {
                    std::invoke(visitor, *actor);
                }
            }
        }

    private:
        static Actor* FindActorInState(const State* state, ActorHandle handle) noexcept;
        friend class Actor;
        bool InvalidateActor(ActorHandle handle) noexcept;
        bool TryBeginActorBorrow(ActorHandle handle) const noexcept;
        void EndActorBorrow() const noexcept;

        class IterationScope final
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
        ActorHandle AddActor(SharedPtr<Actor> actor);
        std::vector<ActorHandle> SnapshotActors() const;
        void FlushPending() const noexcept;

        std::unique_ptr<State> m_state;
    };
}
