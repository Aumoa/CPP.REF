#include "Scene.h"

#include <array>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <type_traits>

namespace
{
    void Require(bool condition, const char* message)
    {
        if (!condition)
        {
            throw std::runtime_error(message);
        }
    }

    struct Counters
    {
        int Alive = 0;
        int Destroyed = 0;
        bool WasDetached = true;
    };

    class TrackedActor final : public libe::Actor
    {
    public:
        explicit TrackedActor(Counters& counters)
            : m_counters(counters)
        {
            Require(GetScene() == nullptr && GetHandle().IsNull(), "Construction occurs before registration.");
            ++m_counters.Alive;
        }

        ~TrackedActor() noexcept override
        {
            --m_counters.Alive;
            ++m_counters.Destroyed;
            m_counters.WasDetached &= GetScene() == nullptr && GetHandle().IsNull();
        }

    private:
        Counters& m_counters;
    };

    class FailingActor final : public libe::Actor
    {
    public:
        FailingActor()
        {
            throw std::runtime_error("Construction failure.");
        }
    };

    struct CleanupResult
    {
        bool CreateRejected = false;
        bool VisitRejected = false;
        bool DestroyRejected = false;
    };

    class CleanupActor final : public libe::Actor
    {
    public:
        CleanupActor(libe::Scene& scene, libe::ActorHandle other, CleanupResult& result)
            : m_scene(scene)
            , m_other(other)
            , m_result(result)
        {
        }

        ~CleanupActor() noexcept override
        {
            try
            {
                (void)m_scene.CreateActor();
            }
            catch (const std::logic_error&)
            {
                m_result.CreateRejected = true;
            }

            try
            {
                m_scene.ForEachActor([](libe::Actor&)
                {
                });
            }
            catch (const std::logic_error&)
            {
                m_result.VisitRejected = true;
            }

            m_result.DestroyRejected = !m_scene.DestroyActor(m_other);
            m_scene.Clear(); // Cleanup reentry is a harmless no-op.
        }

    private:
        libe::Scene& m_scene;
        libe::ActorHandle m_other;
        CleanupResult& m_result;
    };

    void CheckOwnershipAndIdentity()
    {
        using namespace libe;
        Counters counters;
        Scene scene;
        Scene other;
        Actor detached;
        Require(detached.GetScene() == nullptr && detached.GetHandle().IsNull(), "Detached actor compatibility.");
        Require(!scene.IsAlive(ActorHandle()) && !scene.DestroyActor(ActorHandle()), "Null handle rejection.");
        const auto first = scene.CreateActor<TrackedActor>(counters);
        auto* firstPointer = scene.FindActor(first);
        Require(scene.GetActorCount() == 1 && counters.Alive == 1, "Scene owns the new actor.");
        Require(firstPointer->GetScene() == &scene && firstPointer->GetHandle() == first, "Actor ownership metadata.");
        const Scene& readOnly = scene;
        Require(readOnly.FindActor(first) == firstPointer, "Const lookup.");
        Require(!other.IsAlive(first) && !other.DestroyActor(first), "Wrong scene cannot resolve/destroy a handle.");
        Require(scene.DestroyActor(first), "Destroy a live actor.");
        Require(counters.Destroyed == 1 && counters.Alive == 0 && counters.WasDetached, "Destruction detaches ownership first.");
        Require(!scene.IsAlive(first) && !scene.DestroyActor(first), "Repeated deletion and stale handles.");
        const auto replacement = scene.CreateActor<TrackedActor>(counters);
        Require(replacement != first && !scene.IsAlive(first), "Reused slots have new generations.");
        const auto stable = scene.FindActor(replacement);
        for (int index = 0; index < 512; ++index)
        {
            (void)scene.CreateActor();
        }

        Require(scene.FindActor(replacement) == stable, "Actor addresses survive slot vector growth.");
        scene.Clear();
        Require(scene.GetActorCount() == 0 && !scene.IsAlive(replacement) && counters.Alive == 0, "Clear invalidates/destroys all actors.");
        scene.Clear();
        const auto afterClear = scene.CreateActor();
        Require(!scene.IsAlive(first) && !scene.IsAlive(replacement) && scene.IsAlive(afterClear), "Reuse after Clear preserves stale identity.");
        const auto countBeforeFailure = scene.GetActorCount();
        bool failed = false;
        try
        {
            (void)scene.CreateActor<FailingActor>();
        }
        catch (const std::runtime_error&)
        {
            failed = true;
        }

        Require(failed && scene.GetActorCount() == countBeforeFailure && scene.IsAlive(afterClear), "Failed construction publishes no actor.");
    }

    void CheckIteration()
    {
        using namespace libe;
        Counters counters;
        Scene scene;
        const auto first = scene.CreateActor<TrackedActor>(counters);
        const auto second = scene.CreateActor<TrackedActor>(counters);
        const auto third = scene.CreateActor<TrackedActor>(counters);
        int visits = 0;
        int nestedVisits = 0;
        ActorHandle spawned;
        scene.ForEachActor([&](Actor& actor)
        {
            ++visits;
            if (actor.GetHandle() == first)
            {
                Require(scene.DestroyActor(first) && scene.DestroyActor(second), "Delete self and a later actor.");
                Require(!scene.IsAlive(first) && !scene.IsAlive(second) && counters.Destroyed == 0,
                    "Logical invalidation precedes physical destruction.");
                actor.GetTransform().Position = Vector3F(1, 2, 3);
                spawned = scene.CreateActor<TrackedActor>(counters);
                const Scene& readOnly = scene;
                readOnly.ForEachActor([&](const Actor& nested)
                {
                    ++nestedVisits;
                    Require(nested.GetHandle() == third || nested.GetHandle() == spawned,
                        "Nested snapshot contains currently live actors, including newly created ones.");
                    if (nested.GetHandle() == third)
                    {
                        Require(scene.DestroyActor(third), "Delete during const iteration through a mutable owner alias.");
                    }
                });
                Require(counters.Destroyed == 0, "Nested iteration does not flush the outer borrowed actor.");
                Require(actor.GetTransform().Position == Vector3F(1, 2, 3), "Self-deleted actor survives its callback.");
            }
        });
        Require(visits == 1 && nestedVisits == 2, "Skip deleted actors and exclude new actors from the outer snapshot.");
        Require(scene.GetActorCount() == 1 && counters.Destroyed == 3 && scene.IsAlive(spawned), "Outermost completion flushes pending destruction.");
        int laterVisits = 0;
        scene.ForEachActor([&](Actor& actor)
        {
            ++laterVisits;
            Require(actor.GetHandle() == spawned, "Subsequent iteration sees the spawned actor.");
        });
        Require(laterVisits == 1, "Single remaining actor.");
    }

    void CheckSnapshotGrowthAndNestedFailure()
    {
        using namespace libe;
        Counters counters;
        Scene scene;
        const auto first = scene.CreateActor();
        const auto hole = scene.CreateActor();
        const auto last = scene.CreateActor();
        auto* firstPointer = scene.FindActor(first);
        Require(scene.DestroyActor(hole), "Prepare a free slot ahead of the first visitor.");
        int visits = 0;
        scene.ForEachActor([&](Actor& actor)
        {
            ++visits;
            if (actor.GetHandle() == first)
            {
                for (int index = 0; index < 1024; ++index)
                {
                    (void)scene.CreateActor();
                }

                Require(&actor == firstPointer, "Storage growth preserves the active callback's actor.");
                actor.GetTransform().Position = Vector3F(3, 2, 1);
            }
            else
            {
                Require(actor.GetHandle() == last, "Free-slot reuse cannot insert a new actor into the snapshot.");
            }
        });
        Require(visits == 2 && scene.GetActorCount() == 1026, "Snapshot excludes reused and newly appended slots.");
        scene.Clear();
        const auto nested = scene.CreateActor<TrackedActor>(counters);
        scene.ForEachActor([&](Actor& actor)
        {
            bool failed = false;
            try
            {
                scene.ForEachActor([&](Actor& inner)
                {
                    Require(scene.DestroyActor(inner.GetHandle()), "Delete within the nested callback.");
                    throw std::runtime_error("Nested visitor failure.");
                });
            }
            catch (const std::runtime_error&)
            {
                failed = true;
            }

            Require(failed && counters.Destroyed == 0 && actor.GetScene() == &scene,
                "Caught nested failures cannot flush a still-active outer borrow.");
        });
        Require(counters.Destroyed == 1 && !scene.IsAlive(nested), "Nested exception cleanup flushes only at the outer boundary.");
    }

    void CheckClearAndExceptions()
    {
        using namespace libe;
        Counters counters;
        Scene scene;
        const auto original = scene.CreateActor<TrackedActor>(counters);
        (void)scene.CreateActor<TrackedActor>(counters);
        ActorHandle survivor;
        int visits = 0;
        scene.ForEachActor([&](Actor& actor)
        {
            ++visits;
            scene.Clear();
            Require(!scene.IsAlive(original) && scene.GetActorCount() == 0 && counters.Destroyed == 0,
                "Clear during iteration logically removes the entry population.");
            survivor = scene.CreateActor<TrackedActor>(counters);
            Require(actor.GetScene() == &scene, "Pending actor stays attached until physical destruction.");
        });
        Require(visits == 1 && counters.Destroyed == 2 && scene.IsAlive(survivor), "Actors created after Clear survive its snapshot semantics.");
        bool failed = false;
        ActorHandle retainedAfterFailure;
        try
        {
            scene.ForEachActor([&](Actor& actor)
            {
                Require(scene.DestroyActor(actor.GetHandle()), "Queue deletion before throwing.");
                retainedAfterFailure = scene.CreateActor<TrackedActor>(counters);
                throw std::runtime_error("Visitor failure.");
            });
        }
        catch (const std::runtime_error&)
        {
            failed = true;
        }

        Require(failed && counters.Destroyed == 3 && scene.GetActorCount() == 1 && !scene.IsAlive(survivor) &&
            scene.IsAlive(retainedAfterFailure), "Visitor failure flushes deletion without rolling back successful creation.");
        Require(scene.DestroyActor(retainedAfterFailure), "Remove the actor retained after visitor failure.");
        const auto next = scene.CreateActor();
        scene.ForEachActor([&](Actor& actor)
        {
            Require(actor.GetHandle() == next, "Iteration remains usable after visitor failure.");
        });
    }

    void CheckSceneDestructionAndCleanupReentry()
    {
        using namespace libe;
        Counters counters;
        alignas(Scene) std::array<std::byte, sizeof(Scene)> storage;
        auto* scene = std::construct_at(reinterpret_cast<Scene*>(storage.data()));
        const auto stale = scene->CreateActor<TrackedActor>(counters);
        std::destroy_at(scene);
        Require(counters.Destroyed == 1 && counters.WasDetached, "Scene destruction releases actors.");
        scene = std::construct_at(reinterpret_cast<Scene*>(storage.data()));
        const auto fresh = scene->CreateActor();
        Require(!scene->IsAlive(stale) && fresh != stale, "A Scene at the same address cannot revive old handles.");
        std::destroy_at(scene);
        CleanupResult result;
        Scene owner;
        const auto other = owner.CreateActor();
        const auto cleanup = owner.CreateActor<CleanupActor>(owner, other, result);
        Require(owner.DestroyActor(cleanup), "Cleanup probe removal.");
        Require(result.CreateRejected && result.VisitRejected && result.DestroyRejected && owner.IsAlive(other),
            "Destructor mutation cannot reenter registry cleanup.");
        owner.Clear();
        Require(owner.GetActorCount() == 0, "Cleanup completes after rejected reentry.");
        const Scene empty;
        empty.ForEachActor([](const Actor&)
        {
            throw std::runtime_error("Empty const Scene should not visit actors.");
        });
    }
}

int main()
{
    static_assert(std::is_base_of_v<libe::Object, libe::Scene>);
    static_assert(!std::is_copy_constructible_v<libe::Scene> && !std::is_move_constructible_v<libe::Scene>);
    static_assert(sizeof(libe::ActorHandle) == 16);
    static_assert(libe::ActorHandle().IsNull());
    static_assert(std::is_same_v<decltype(std::declval<libe::Scene&>().FindActor(libe::ActorHandle())), libe::Actor*>);
    static_assert(std::is_same_v<decltype(std::declval<const libe::Scene&>().FindActor(libe::ActorHandle())), const libe::Actor*>);
    try
    {
        CheckOwnershipAndIdentity();
        CheckIteration();
        CheckSnapshotGrowthAndNestedFailure();
        CheckClearAndExceptions();
        CheckSceneDestructionAndCleanupReentry();
        std::cout << "Scene and Actor lifetime checks passed.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
