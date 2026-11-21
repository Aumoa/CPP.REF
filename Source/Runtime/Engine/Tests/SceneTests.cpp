#include "Scene.h"
#include "Engine.h"
#include "WeakPtr.h"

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

        virtual ~TrackedActor() noexcept override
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

        virtual ~CleanupActor() noexcept override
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

    void CheckEngineOwnership()
    {
        using namespace libe;
        SharedPtr<Scene> retained;
        SharedPtr<Actor> child;
        {
            Engine engine;
            retained = engine.GetScene();
            const auto handle = retained->CreateActor();
            child = retained->GetActorReference(handle);
            const auto readOnly = std::as_const(engine).GetScene();
            Require(readOnly.Get() == retained.Get(), "Engine exposes retained const/mutable Scene views.");
        }
        Require(!retained && !child, "Engine destruction invalidates its Scene and children despite external owners.");
        Engine engine;
        retained = engine.GetScene();
        engine.Shutdown();
        engine.Shutdown();
        Require(!retained && !engine.GetScene(), "Explicit shutdown is repeatable and invalidates the root Scene.");
    }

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
                actor.GetTransform().Position = Vector3f(1, 2, 3);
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
                Require(actor.GetTransform().Position == Vector3f(1, 2, 3), "Self-deleted actor survives its callback.");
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
                actor.GetTransform().Position = Vector3f(3, 2, 1);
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

    class DestroySceneOnRemoval final : public libe::Actor
    {
    public:
        explicit DestroySceneOnRemoval(libe::SharedPtr<libe::Scene>& scene) noexcept
            : m_scene(scene)
        {
        }

        virtual ~DestroySceneOnRemoval() noexcept override
        {
            m_scene.Destroy();
        }

    private:
        libe::SharedPtr<libe::Scene>& m_scene;
    };

    class DestroySiblingOnRemoval final : public libe::Actor
    {
    public:
        explicit DestroySiblingOnRemoval(libe::SharedPtr<libe::Actor>& sibling) noexcept
            : m_sibling(sibling)
        {
        }

        virtual ~DestroySiblingOnRemoval() noexcept override
        {
            m_sibling.Destroy();
        }

    private:
        libe::SharedPtr<libe::Actor>& m_sibling;
    };

    void CheckDestructionDuringCleanup()
    {
        using namespace libe;
        auto scene = MakeShared<Scene>();
        Counters counters;
        const auto rawHandle = scene->CreateActor<TrackedActor>(counters);
        Require(scene->FindActor(rawHandle)->Destroy() && counters.Alive == 0 && scene->GetActorCount() == 0,
            "Direct raw Destroy can release its only registry reference during notification.");
        const auto siblingHandle = scene->CreateActor<TrackedActor>(counters);
        auto sibling = scene->GetActorReference(siblingHandle);
        const auto trigger = scene->CreateActor<DestroySiblingOnRemoval>(sibling);
        Require(scene->DestroyActor(trigger) && !sibling && scene->GetActorCount() == 0 && counters.Alive == 0,
            "Direct sibling Destroy during cleanup still drains its registry slot.");

        (void)scene->CreateActor<DestroySceneOnRemoval>(scene);
        (void)scene->CreateActor<TrackedActor>(counters);
        scene.Get()->Clear();
        Require(!scene && counters.Alive == 0,
            "Raw Clear pins a shared Scene if child cleanup destroys the Scene itself.");
    }

    void CheckSharedOwnership()
    {
        using namespace libe;
        Counters counters;
        auto scene = MakeShared<Scene>();
        const auto handle = scene->CreateActor<TrackedActor>(counters);
        auto retained = scene->GetActorReference(handle);
        WeakPtr<Actor> weak = retained;
        const auto readOnly = std::as_const(*scene).GetActorReference(handle);
        Require(readOnly.Get() == retained.Get() && retained.GetStrongCount() == 3,
            "Registry and external const/mutable references share one control block.");
        scene->ForEachActor([&](Actor& actor)
        {
            Require(retained.Destroy(), "External Destroy removes the registered Actor.");
            Require(!retained && weak.IsExpired() && !weak.Lock() && !scene->IsAlive(handle) &&
                scene->GetActorCount() == 0 && !scene->GetActorReference(handle),
                "Direct destruction invalidates every owning/identity view immediately.");
            Require(counters.Alive == 1 && actor.GetHandle() == handle,
                "Current iteration retains physical lifetime and attachment metadata.");
        });
        Require(counters.Destroyed == 1 && counters.WasDetached && !readOnly,
            "External references cannot prolong an explicitly removed Actor.");
        Require(!retained.Destroy() && !scene->DestroyActor(handle), "Repeated removal is harmless.");
        bool rejected = false;
        try
        {
            retained->Tick(0);
        }
        catch (const std::runtime_error&)
        {
            rejected = true;
        }
        Require(rejected, "Destroyed external references reject access.");

        const auto next = scene->CreateActor<TrackedActor>(counters);
        auto child = scene->GetActorReference(next);
        {
            auto call = child.Borrow();
            scene.Reset();
            Require(!child && counters.Alive == 1 && call->GetScene() == nullptr && call->GetHandle().IsNull(),
                "Parent final release invalidates children and detaches surviving active calls.");
        }
        Require(counters.Alive == 0 && counters.Destroyed == 2, "Only an active call can delay physical destruction.");

        scene = MakeShared<Scene>();
        (void)scene->CreateActor<TrackedActor>(counters);
        auto* rawScene = scene.Get();
        rawScene->ForEachActor([&](Actor&)
        {
            scene.Reset();
            Require(counters.Alive == 1 && rawScene->GetActorCount() == 0,
                "A registry operation pins its shared Scene through a reentrant last release.");
        });
        Require(counters.Alive == 0, "Operation cleanup releases both Scene and Actor after the callback.");

        scene = MakeShared<Scene>();
        (void)scene->CreateActor<TrackedActor>(counters);
        rawScene = scene.Get();
        bool threw = false;
        try
        {
            std::as_const(*rawScene).ForEachActor([&](const Actor&)
            {
                scene.Destroy();
                throw std::runtime_error("Unwind a destroyed shared Scene.");
            });
        }
        catch (const std::runtime_error&)
        {
            threw = true;
        }
        Require(threw && !scene && counters.Alive == 0, "Const iteration safely unwinds forced Scene destruction.");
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
        CheckDestructionDuringCleanup();
        CheckEngineOwnership();
        CheckSharedOwnership();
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
