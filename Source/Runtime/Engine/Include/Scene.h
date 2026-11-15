#pragma once

#include <Actor.h>
#include <concepts>
#include <cstddef>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace libe
{
    // Single-threaded native owner. No serialization, hierarchy or lifecycle callbacks yet.
    class Scene final : public Object
    {
    public:
        Scene();
        ~Scene() noexcept override;
        Scene(const Scene&) = delete;
        Scene& operator=(const Scene&) = delete;
        Scene(Scene&&) = delete;
        Scene& operator=(Scene&&) = delete;

        template<class ActorType = Actor, class... Arguments>
            requires std::derived_from<ActorType, Actor> && std::constructible_from<ActorType, Arguments...>
        ActorHandle CreateActor(Arguments&&... arguments)
        {
            EnsureCanCreate();
            return AddActor(std::make_unique<ActorType>(std::forward<Arguments>(arguments)...));
        }

        Actor* FindActor(ActorHandle handle) noexcept;
        const Actor* FindActor(ActorHandle handle) const noexcept;
        bool IsAlive(ActorHandle handle) const noexcept;
        std::size_t GetActorCount() const noexcept;
        // Logical deletion is immediate; physical destruction waits for outermost iteration.
        bool DestroyActor(ActorHandle handle) noexcept;
        void Clear() noexcept;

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
        class IterationScope final
        {
        public:
            explicit IterationScope(const Scene& scene);
            ~IterationScope() noexcept;
            IterationScope(const IterationScope&) = delete;
            IterationScope& operator=(const IterationScope&) = delete;

        private:
            const Scene& m_scene;
        };

        void EnsureCanCreate() const;
        ActorHandle AddActor(std::unique_ptr<Actor> actor);
        std::vector<ActorHandle> SnapshotActors() const;
        void FlushPending() const noexcept;

        struct State;
        std::unique_ptr<State> m_state;
    };
}
