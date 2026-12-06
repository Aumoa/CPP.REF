#include "Scene.h"
#include "CameraComponent.h"
#include "Engine.h"
#include "WeakPtr.h"

#include <array>
#include <cmath>
#include <iostream>
#include <memory>
#include <numbers>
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

    void CheckRuntimeCreation()
    {
        using namespace libe;
        auto scene = MakeShared<Scene>();
        auto actor = scene->CreateActor(*Actor::StaticType());
        Require(scene->ContainsActor(actor) && actor->GetScene() == scene.Get(),
            "Runtime creation must attach the Actor to its Scene.");
        bool rejected = false;
        try
        {
            scene->CreateActor(*Component::StaticType());
        }
        catch (const std::invalid_argument&)
        {
            rejected = true;
        }
        Require(rejected && scene->GetActorCount() == 1, "Unrelated runtime types cannot alter the Scene.");
        auto component = actor->AddComponent(*CameraComponent::StaticType());
        Require(scene->DestroyActor(actor) && !actor && !component,
            "Runtime-created Actors retain normal child invalidation.");
    }

    void CheckHierarchy()
    {
        using namespace libe;
        const auto scene = MakeShared<Scene>();
        const auto child = scene->CreateActor();
        const auto root = scene->CreateActor();
        const auto leaf = scene->CreateActor();
        const auto unrelated = scene->CreateActor();
        const Quaternionf rotation = Quaternionf::FromAxisAngle(Vector3f(0, 0, 1), std::numbers::pi_v<float> / 4);
        root->SetTransform(Transformf
        {
            .Position = Vector3f(3, 5, 7),
            .Scale = Vector3f(2, 3, 4),
        });
        child->SetTransform(Transformf
        {
            .Position = Vector3f(1, 2, 3),
            .Rotation = rotation,
        });
        leaf->GetTransform().Position = Vector3f(2, 0, 0);
        child->SetParent(root);
        leaf->SetParent(child);
        const auto local = leaf->GetTransform();
        const auto expected = local.GetMatrix() * child->GetTransform().GetMatrix() * root->GetTransform().GetMatrix();
        Require(leaf->GetWorldMatrix() == expected && (leaf->GetWorldPosition() - expected.TransformPoint(Vector3f())).Length() < 1e-5f,
            "World pose must include the complete affine hierarchy.");
        root->GetTransform().Position[0] += 2.0f;
        Require(std::abs((leaf->GetWorldPosition() - expected.TransformPoint(Vector3f()))[0] - 2.0f) < 1e-5f,
            "Existing mutable Transform access must update descendants.");
        Require(root->GetChildCount() == 1 && root->GetChild(0) == child && !root->GetChild(-1), "Invalid hierarchy enumeration.");
        root->SetActive(false);
        Require(leaf->IsActive() && !leaf->IsActiveInHierarchy(), "An inactive parent did not suppress its descendants.");
        root->SetActive(true);

        const auto otherScene = MakeShared<Scene>();
        const auto otherActor = otherScene->CreateActor();
        for (const auto& invalid : {leaf, otherActor, root})
        {
            bool rejected = false;
            try
            {
                root->SetParent(invalid);
            }
            catch (const std::invalid_argument&)
            {
                rejected = true;
            }
            Require(rejected && !root->GetParent(), "Invalid parenting must leave the original hierarchy intact.");
        }
        leaf->SetParent(nullptr);
        Require(child->GetChildCount() == 0 && leaf->GetWorldMatrix() == local.GetMatrix(), "Unparenting must preserve local values.");
        leaf->SetParent(child);
        scene->ForEachActor([&](Actor& actor)
        {
            if (&actor == root.Get())
            {
                root.Destroy();
                Require(!root && !child && !leaf && unrelated && scene->GetActorCount() == 1,
                    "Parent destruction must invalidate the subtree before returning to the caller.");
            }
        });
        const auto clearing = MakeShared<Scene>();
        const auto earlyChild = clearing->CreateActor();
        const auto lateParent = clearing->CreateActor();
        earlyChild->SetParent(lateParent);
        clearing->Clear();
        Require(!earlyChild && !lateParent && clearing->GetActorCount() == 0,
            "Clearing a scene must remove children registered before their parents.");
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
            Require(GetScene() == nullptr, "Construction occurs before registration.");
            ++m_counters.Alive;
        }

        virtual ~TrackedActor() noexcept override
        {
            --m_counters.Alive;
            ++m_counters.Destroyed;
            m_counters.WasDetached &= GetScene() == nullptr;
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
        CleanupActor(libe::Scene& scene, libe::SharedPtr<libe::Actor> other, CleanupResult& result)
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
        libe::SharedPtr<libe::Actor> m_other;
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
            Require(retained && retained->GetActorCount() == 0, "A new Engine Scene has no default actors.");
            const auto reference = retained->CreateActor();
            child = reference;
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
        SharedPtr<Actor> caller = scene.CreateActor();
        WeakPtr<Actor> observed = caller;
        caller.Reset();
        Require(scene.ContainsActor(observed.Lock()), "Releasing the creation result leaves Scene ownership intact.");
        Require(scene.DestroyActor(observed.Lock()) && observed.IsExpired(), "Weak selection expires on registry removal.");
        Require(detached.GetScene() == nullptr, "Detached actor compatibility.");
        Require(!scene.ContainsActor(nullptr) && !scene.DestroyActor(nullptr), "Null reference rejection.");
        const auto first = scene.CreateActor<TrackedActor>(counters);
        auto* firstPointer = first.Get();
        Require(scene.GetActorCount() == 1 && counters.Alive == 1, "Scene owns the new actor.");
        Require(firstPointer->GetScene() == &scene && firstPointer == first.Get(), "Actor ownership metadata.");
        const Scene& readOnly = scene;
        Require(readOnly.ContainsActor(first), "Const membership query.");
        Require(!other.ContainsActor(first) && !other.DestroyActor(first), "Wrong scene cannot resolve/destroy a reference.");
        Require(scene.DestroyActor(first), "Destroy a live actor.");
        Require(counters.Destroyed == 1 && counters.Alive == 0 && counters.WasDetached, "Destruction detaches ownership first.");
        Require(!scene.ContainsActor(first) && !scene.DestroyActor(first), "Repeated deletion and invalid references.");
        const auto replacement = scene.CreateActor<TrackedActor>(counters);
        Require(replacement != first && !scene.ContainsActor(first), "Reusing a slot cannot revive an invalid SharedPtr.");
        const auto stable = replacement.Get();
        for (int index = 0; index < 512; ++index)
        {
            (void)scene.CreateActor();
        }

        Require(replacement.Get() == stable, "Actor addresses survive slot vector growth.");
        scene.Clear();
        Require(scene.GetActorCount() == 0 && !scene.ContainsActor(replacement) && counters.Alive == 0, "Clear invalidates/destroys all actors.");
        scene.Clear();
        const auto afterClear = scene.CreateActor();
        Require(!scene.ContainsActor(first) && !scene.ContainsActor(replacement) && scene.ContainsActor(afterClear), "Reuse after Clear preserves stale identity.");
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

        Require(failed && scene.GetActorCount() == countBeforeFailure && scene.ContainsActor(afterClear), "Failed construction publishes no actor.");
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
        SharedPtr<Actor> spawned;
        scene.ForEachActor([&](Actor& actor)
        {
            ++visits;
            if (&actor == first.Get())
            {
                Require(scene.DestroyActor(first) && scene.DestroyActor(second), "Delete self and a later actor.");
                Require(!scene.ContainsActor(first) && !scene.ContainsActor(second) && counters.Destroyed == 0,
                    "Logical invalidation precedes physical destruction.");
                actor.GetTransform().Position = Vector3f(1, 2, 3);
                spawned = scene.CreateActor<TrackedActor>(counters);
                const Scene& readOnly = scene;
                readOnly.ForEachActor([&](const Actor& nested)
                {
                    ++nestedVisits;
                    Require(&nested == third.Get() || &nested == spawned.Get(),
                        "Nested snapshot contains currently live actors, including newly created ones.");
                    if (&nested == third.Get())
                    {
                        Require(scene.DestroyActor(third), "Delete during const iteration through a mutable owner alias.");
                    }
                });
                Require(counters.Destroyed == 0, "Nested iteration does not flush the outer borrowed actor.");
                Require(actor.GetTransform().Position == Vector3f(1, 2, 3), "Self-deleted actor survives its callback.");
            }
        });
        Require(visits == 1 && nestedVisits == 2, "Skip deleted actors and exclude new actors from the outer snapshot.");
        Require(scene.GetActorCount() == 1 && counters.Destroyed == 3 && scene.ContainsActor(spawned), "Outermost completion flushes pending destruction.");
        int laterVisits = 0;
        scene.ForEachActor([&](Actor& actor)
        {
            ++laterVisits;
            Require(&actor == spawned.Get(), "Subsequent iteration sees the spawned actor.");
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
        auto* firstPointer = first.Get();
        Require(scene.DestroyActor(hole), "Prepare a free slot ahead of the first visitor.");
        int visits = 0;
        scene.ForEachActor([&](Actor& actor)
        {
            ++visits;
            if (&actor == first.Get())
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
                Require(&actor == last.Get(), "Free-slot reuse cannot insert a new actor into the snapshot.");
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
                    Require(inner.Destroy(), "Delete within the nested callback.");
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
        Require(counters.Destroyed == 1 && !scene.ContainsActor(nested), "Nested exception cleanup flushes only at the outer boundary.");
    }

    void CheckClearAndExceptions()
    {
        using namespace libe;
        Counters counters;
        Scene scene;
        const auto original = scene.CreateActor<TrackedActor>(counters);
        (void)scene.CreateActor<TrackedActor>(counters);
        SharedPtr<Actor> survivor;
        int visits = 0;
        scene.ForEachActor([&](Actor& actor)
        {
            ++visits;
            scene.Clear();
            Require(!scene.ContainsActor(original) && scene.GetActorCount() == 0 && counters.Destroyed == 0,
                "Clear during iteration logically removes the entry population.");
            survivor = scene.CreateActor<TrackedActor>(counters);
            Require(actor.GetScene() == &scene, "Pending actor stays attached until physical destruction.");
        });
        Require(visits == 1 && counters.Destroyed == 2 && scene.ContainsActor(survivor), "Actors created after Clear survive its snapshot semantics.");
        bool failed = false;
        SharedPtr<Actor> retainedAfterFailure;
        try
        {
            scene.ForEachActor([&](Actor& actor)
            {
                Require(actor.Destroy(), "Queue deletion before throwing.");
                retainedAfterFailure = scene.CreateActor<TrackedActor>(counters);
                throw std::runtime_error("Visitor failure.");
            });
        }
        catch (const std::runtime_error&)
        {
            failed = true;
        }

        Require(failed && counters.Destroyed == 3 && scene.GetActorCount() == 1 && !scene.ContainsActor(survivor) &&
            scene.ContainsActor(retainedAfterFailure), "Visitor failure flushes deletion without rolling back successful creation.");
        Require(scene.DestroyActor(retainedAfterFailure), "Remove the actor retained after visitor failure.");
        const auto next = scene.CreateActor();
        scene.ForEachActor([&](Actor& actor)
        {
            Require(&actor == next.Get(), "Iteration remains usable after visitor failure.");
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
        libe::SharedPtr<Scene> scene = MakeShared<Scene>();
        Counters counters;
        const auto rawReference = scene->CreateActor<TrackedActor>(counters);
        Require(rawReference.Get()->Destroy() && counters.Alive == 0 && scene->GetActorCount() == 0,
            "Direct raw Destroy can release its only registry reference during notification.");
        const auto siblingReference = scene->CreateActor<TrackedActor>(counters);
        SharedPtr<Actor> sibling = siblingReference;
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
        libe::SharedPtr<Scene> scene = MakeShared<Scene>();
        const auto reference = scene->CreateActor<TrackedActor>(counters);
        auto retained = reference;
        WeakPtr<Actor> weak = retained;
        const auto readOnly = std::as_const(*reference).AsRef();
        Require(readOnly.Get() == retained.Get() && retained.GetStrongCount() == 4,
            "Registry and external const/mutable references share one control block.");
        scene->ForEachActor([&](Actor& actor)
        {
            Require(retained.Destroy(), "External Destroy removes the registered Actor.");
            Require(!retained && weak.IsExpired() && !weak.Lock() && !scene->ContainsActor(reference) &&
                scene->GetActorCount() == 0 && !reference,
                "Direct destruction invalidates every owning/reference view immediately.");
            Require(counters.Alive == 1 && actor.GetScene() == scene.Get(),
                "Current iteration retains physical lifetime and attachment metadata.");
        });
        Require(counters.Destroyed == 1 && counters.WasDetached && !readOnly,
            "External references cannot prolong an explicitly removed Actor.");
        Require(!retained.Destroy() && !scene->DestroyActor(reference), "Repeated removal is harmless.");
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
        auto child = next;
        {
            auto call = child.Borrow();
            scene.Reset();
            Require(!child && counters.Alive == 1 && call->GetScene() == nullptr,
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
        Require(!scene->ContainsActor(stale) && fresh != stale, "A Scene at the same address cannot revive expired references.");
        std::destroy_at(scene);
        CleanupResult result;
        Scene owner;
        const auto other = owner.CreateActor();
        const auto cleanup = owner.CreateActor<CleanupActor>(owner, other, result);
        Require(owner.DestroyActor(cleanup), "Cleanup probe removal.");
        Require(result.CreateRejected && result.VisitRejected && result.DestroyRejected && owner.ContainsActor(other),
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

#if defined(LIBE_TEST_SUITE)
int RunSceneTests()
#else
int main()
#endif
{
    static_assert(std::is_base_of_v<libe::Object, libe::Scene>);
    static_assert(!std::is_copy_constructible_v<libe::Scene> && !std::is_move_constructible_v<libe::Scene>);
    static_assert(std::is_same_v<decltype(std::declval<libe::Scene&>().CreateActor<TrackedActor>(
        std::declval<Counters&>())), libe::SharedRef<TrackedActor>>);
    try
    {
        CheckDestructionDuringCleanup();
        CheckRuntimeCreation();
        CheckHierarchy();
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
