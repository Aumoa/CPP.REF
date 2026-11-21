#include "CameraComponent.h"
#include "Scene.h"
#include "WeakPtr.h"

#include <array>
#include <iostream>
#include <limits>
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

    struct Counts
    {
        int Components = 0;
        int Destroyed = 0;
        int ActorsDestroyed = 0;
        bool Detached = true;
        bool ComponentsGoneBeforeActor = true;
    };

    class Tracked : public libe::Component
    {
    public:
        explicit Tracked(Counts& counts)
            : m_counts(counts)
        {
            Require(GetOwner() == nullptr && GetHandle().IsNull(), "Register only after component construction.");
            ++counts.Components;
        }

        virtual ~Tracked() noexcept override
        {
            --m_counts.Components;
            ++m_counts.Destroyed;
            m_counts.Detached &= GetOwner() == nullptr && GetHandle().IsNull();
        }

        int Value = 42;

    private:
        Counts& m_counts;
    };

    struct OtherBase
    {
        virtual ~OtherBase() noexcept = default;
        int Padding = 9;
    };

    class MultiComponent final : public OtherBase, public Tracked
    {
    public:
        explicit MultiComponent(Counts& counts)
            : Tracked(counts)
        {
        }
    };

    class CountedActor final : public libe::Actor
    {
    public:
        explicit CountedActor(Counts& counts)
            : m_counts(counts)
        {
        }

        virtual ~CountedActor() noexcept override
        {
            ++m_counts.ActorsDestroyed;
            m_counts.ComponentsGoneBeforeActor &= GetComponentCount() == 0 && m_counts.Components == 0;
        }

    private:
        Counts& m_counts;
    };

    class FailingComponent final : public libe::Component
    {
    public:
        FailingComponent()
        {
            throw std::runtime_error("Component construction failed.");
        }
    };

    class DeleteOwnerInConstructor final : public libe::Component
    {
    public:
        DeleteOwnerInConstructor(libe::Scene& scene, libe::ActorHandle owner)
        {
            Require(scene.DestroyActor(owner), "Constructor may request owner deletion through the Scene.");
        }
    };

    class DeleteOwnerOnRemoval final : public libe::Component
    {
    public:
        DeleteOwnerOnRemoval(libe::Scene& scene, libe::ActorHandle owner, bool& removed)
            : m_scene(scene)
            , m_owner(owner)
            , m_removed(removed)
        {
        }

        virtual ~DeleteOwnerOnRemoval() noexcept override
        {
            m_removed = m_scene.DestroyActor(m_owner);
        }

    private:
        libe::Scene& m_scene;
        libe::ActorHandle m_owner;
        bool& m_removed;
    };

    struct CleanupResult
    {
        bool AddRejected = false;
        bool VisitRejected = false;
        bool RemoveRejected = false;
    };

    class ReentrantCleanup final : public libe::Component
    {
    public:
        ReentrantCleanup(libe::Actor& owner, libe::ComponentHandle other, Counts& counts, CleanupResult& result)
            : m_owner(owner)
            , m_other(other)
            , m_counts(counts)
            , m_result(result)
        {
        }

        virtual ~ReentrantCleanup() noexcept override
        {
            try
            {
                (void)m_owner.AddComponent<Tracked>(m_counts);
            }
            catch (const std::logic_error&)
            {
                m_result.AddRejected = true;
            }

            try
            {
                m_owner.ForEachComponent([](libe::Component&)
                {
                });
            }
            catch (const std::logic_error&)
            {
                m_result.VisitRejected = true;
            }

            m_result.RemoveRejected = !m_owner.RemoveComponent(m_other);
            m_owner.ClearComponents();
        }

    private:
        libe::Actor& m_owner;
        libe::ComponentHandle m_other;
        Counts& m_counts;
        CleanupResult& m_result;
    };

    class DestroySiblingOnRemoval final : public libe::Component
    {
    public:
        explicit DestroySiblingOnRemoval(libe::SharedPtr<libe::Component>& sibling) noexcept
            : m_sibling(sibling)
        {
        }

        virtual ~DestroySiblingOnRemoval() noexcept override
        {
            m_sibling.Destroy();
        }

    private:
        libe::SharedPtr<libe::Component>& m_sibling;
    };

    class DestroySceneOnRemoval final : public libe::Component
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

    void CheckSharedCleanup()
    {
        using namespace libe;
        auto scene = MakeShared<Scene>();
        Counts counts;
        const auto actorHandle = scene->CreateActor<CountedActor>(counts);
        auto actor = scene->GetActorReference(actorHandle);
        const auto siblingHandle = actor->AddComponent<Tracked>(counts);
        auto sibling = actor->GetComponentReference(siblingHandle);
        const auto trigger = actor->AddComponent<DestroySiblingOnRemoval>(sibling);
        Require(actor->RemoveComponent(trigger) && !sibling && actor->GetComponentCount() == 0 && counts.Components == 0,
            "Direct sibling Destroy during component cleanup cannot leak a pinned slot.");
        const auto parentTrigger = actor->AddComponent<DestroySceneOnRemoval>(scene);
        (void)actor->AddComponent<Tracked>(counts);
        const bool removed = actor->RemoveComponent(parentTrigger);
        Require(removed && !scene && !actor && counts.Components == 0 && counts.ActorsDestroyed == 1,
            "A removal destructor can invalidate the entire shared parent chain safely.");
    }

    void CheckSharedComponentOwnership()
    {
        using namespace libe;
        Counts counts;
        auto scene = MakeShared<Scene>();
        const auto handle = scene->CreateActor<CountedActor>(counts);
        auto actor = scene->GetActorReference(handle);
        const auto componentHandle = actor->AddComponent<MultiComponent>(counts);
        auto component = actor->GetComponentReference(componentHandle);
        const auto readOnly = std::as_const(*actor).GetComponentReference(componentHandle);
        WeakPtr<Component> weak = component;
        Require(component.Get() == actor->FindComponent(componentHandle) && readOnly.Get() == component.Get(),
            "Component references retain the same adjusted native object.");
        actor->ForEachComponent([&](Component& current)
        {
            Require(current.Destroy(), "Direct Object.Destroy notifies the component registry.");
            Require(!component && !readOnly && weak.IsExpired() && !weak.Lock() &&
                !actor->FindComponent(componentHandle) && actor->GetComponentCount() == 0 && counts.Components == 1,
                "Direct component destruction invalidates references while the visitor is pinned.");
        });
        Require(counts.Components == 0 && counts.Detached && !actor->RemoveComponent(componentHandle),
            "Removed components detach and die despite retained strong references.");

        const auto childHandle = actor->AddComponent<Tracked>(counts);
        auto child = actor->GetComponentReference(childHandle);
        {
            auto childCall = child.Borrow();
            scene.Destroy();
            Require(!scene && !actor && !child && counts.ActorsDestroyed == 1 && counts.Components == 1 &&
                childCall->GetOwner() == nullptr && childCall->GetHandle().IsNull(),
                "A borrowed child can finish after both parents die without dangling attachment metadata.");
        }
        Require(counts.Components == 0 && counts.Detached, "Final active child borrow releases the component.");

        auto detached = MakeShared<Actor>();
        const auto detachedChildHandle = detached->AddComponent<Tracked>(counts);
        auto detachedChild = detached->GetComponentReference(detachedChildHandle);
        detached.Get()->ForEachComponent([&](Component& current)
        {
            detached.Reset();
            Require(!detachedChild && counts.Components == 1 && current.GetOwner() != nullptr,
                "Detached shared Actor operations pin the owner and child through final release.");
        });
        Require(counts.Components == 0 && counts.Detached, "Detached operation cleanup releases the invalid child.");

        scene = MakeShared<Scene>();
        const auto callbackOwner = scene->CreateActor<CountedActor>(counts);
        actor = scene->GetActorReference(callbackOwner);
        (void)actor->AddComponent<Tracked>(counts);
        actor.Get()->ForEachComponent([&](Component&)
        {
            scene.Reset();
            Require(!actor && counts.Components == 1, "Component callbacks also pin the Scene during its final release.");
        });
        Require(counts.Components == 0 && counts.Detached, "Component operation finishes safely after Scene release.");
    }

    void CheckOwnershipAndTypes()
    {
        using namespace libe;
        Counts counts;
        Actor actor;
        Actor other;
        Require(actor.GetComponentCount() == 0 && !actor.RemoveComponent(ComponentHandle()), "Empty actor storage.");
        const auto handle = actor.AddComponent<MultiComponent>(counts);
        auto* component = actor.FindComponent<MultiComponent>(handle);
        Require(component != nullptr && component->GetOwner() == &actor && component->GetHandle() == handle,
            "Component ownership and typed lookup.");
        Require(actor.GetComponent<MultiComponent>() == component && actor.GetComponent<Tracked>() == component &&
            actor.GetComponent<Component>() == component, "Typed query supports base classes and pointer adjustment.");
        Require(actor.GetComponent<CameraComponent>() == nullptr, "Unrelated component type is absent.");
        const Actor& readOnly = actor;
        Require(readOnly.FindComponent<MultiComponent>(handle) == component && readOnly.GetComponent<Tracked>() == component,
            "Const lookup preserves type and pointer adjustment.");
        const auto otherHandle = other.AddComponent<Tracked>(counts);
        Require(!other.IsComponentAlive(handle) && !actor.IsComponentAlive(otherHandle), "Cross-actor handle rejection.");
        Require(actor.RemoveComponent(handle) && counts.Destroyed == 1 && counts.Detached, "Removal destroys virtually and detaches first.");
        Require(!actor.RemoveComponent(handle), "Repeated removal is harmless.");
        const auto replacement = actor.AddComponent<Tracked>(counts);
        Require(replacement != handle && !actor.IsComponentAlive(handle), "Slot reuse preserves stale-handle invalidation.");
        auto* stable = actor.FindComponent(replacement);
        for (int index = 0; index < 256; ++index)
        {
            (void)actor.AddComponent<Tracked>(counts);
        }

        Require(actor.FindComponent(replacement) == stable, "Component addresses survive slot growth.");
        actor.ClearComponents();
        Require(actor.GetComponentCount() == 0 && !actor.IsComponentAlive(replacement), "Clear invalidates the registry.");
        bool failed = false;
        try
        {
            (void)actor.AddComponent<FailingComponent>();
        }
        catch (const std::runtime_error&)
        {
            failed = true;
        }

        Require(failed && actor.GetComponentCount() == 0, "Failed component construction publishes nothing.");
        const auto afterClear = actor.AddComponent<Tracked>(counts);
        Require(!actor.IsComponentAlive(handle) && afterClear != replacement, "Clear preserves generation history.");
    }

    void CheckIterationAndExceptions()
    {
        using namespace libe;
        Counts counts;
        Actor actor;
        const auto first = actor.AddComponent<Tracked>(counts);
        const auto second = actor.AddComponent<Tracked>(counts);
        const auto third = actor.AddComponent<Tracked>(counts);
        ComponentHandle spawned;
        int visits = 0;
        int nestedVisits = 0;
        actor.ForEachComponent([&](Component& component)
        {
            ++visits;
            if (component.GetHandle() == first)
            {
                Require(actor.RemoveComponent(first) && actor.RemoveComponent(second), "Remove self and a later component.");
                Require(counts.Destroyed == 0 && !actor.IsComponentAlive(first), "Removal is logical until outer scope exits.");
                spawned = actor.AddComponent<Tracked>(counts);
                const Actor& readOnly = actor;
                readOnly.ForEachComponent([&](const Component& inner)
                {
                    ++nestedVisits;
                    if (inner.GetHandle() == third)
                    {
                        Require(actor.RemoveComponent(third), "Remove through a mutable owner during const visitation.");
                    }
                });
                Require(counts.Destroyed == 0 && static_cast<Tracked&>(component).Value == 42,
                    "Nested visitation does not invalidate the outer borrowed component.");
            }
        });
        Require(visits == 1 && nestedVisits == 2 && counts.Destroyed == 3 && actor.IsComponentAlive(spawned),
            "Snapshot excludes later additions and skips removals.");
        ComponentHandle survivor;
        actor.ForEachComponent([&](Component&)
        {
            actor.ClearComponents();
            survivor = actor.AddComponent<Tracked>(counts);
        });
        Require(actor.GetComponentCount() == 1 && actor.IsComponentAlive(survivor), "Addition after Clear survives its entry population.");
        bool failed = false;
        try
        {
            actor.ForEachComponent([&](Component& component)
            {
                Require(actor.RemoveComponent(component.GetHandle()), "Remove before throwing.");
                throw std::runtime_error("Visitor failure.");
            });
        }
        catch (const std::runtime_error&)
        {
            failed = true;
        }

        Require(failed && counts.Components == 0 && actor.GetComponentCount() == 0, "Exception unwinding flushes pending components.");
        const auto next = actor.AddComponent<Tracked>(counts);
        int afterFailure = 0;
        actor.ForEachComponent([&](Component& component)
        {
            ++afterFailure;
            Require(component.GetHandle() == next, "Registry remains usable after visitor failure.");
        });
        Require(afterFailure == 1, "Visit after exception.");
        const auto hole = actor.AddComponent<Tracked>(counts);
        const auto tail = actor.AddComponent<Tracked>(counts);
        Require(actor.RemoveComponent(hole), "Prepare a reusable component slot.");
        int growthVisits = 0;
        actor.ForEachComponent([&](Component& component)
        {
            ++growthVisits;
            if (component.GetHandle() == next)
            {
                for (int index = 0; index < 256; ++index)
                {
                    (void)actor.AddComponent<Tracked>(counts);
                }

                Require(static_cast<Tracked&>(component).Value == 42, "Growth preserves the active borrowed component.");
            }
            else
            {
                Require(component.GetHandle() == tail, "Snapshot excludes reused slots and appended components.");
            }
        });
        Require(growthVisits == 2 && actor.GetComponentCount() == 258, "Snapshot is stable across storage growth.");
        actor.ClearComponents();
        (void)actor.AddComponent<Tracked>(counts);
        actor.ForEachComponent([&](Component& component)
        {
            bool nestedFailed = false;
            try
            {
                actor.ForEachComponent([&](Component& inner)
                {
                    Require(actor.RemoveComponent(inner.GetHandle()), "Nested removal before exception.");
                    throw std::runtime_error("Nested component failure.");
                });
            }
            catch (const std::runtime_error&)
            {
                nestedFailed = true;
            }

            Require(nestedFailed && counts.Components == 1 && static_cast<Tracked&>(component).Value == 42,
                "Caught nested failure cannot destroy an outer borrowed component.");
        });
        Require(counts.Components == 0, "Outermost component scope flushes nested exception cleanup.");
    }

    void CheckOwnerDeletion()
    {
        using namespace libe;
        Counts counts;
        bool requested = false;
        Scene scene;
        const auto ownerHandle = scene.CreateActor<CountedActor>(counts);
        auto* owner = scene.FindActor(ownerHandle);
        const auto first = owner->AddComponent<Tracked>(counts);
        (void)owner->AddComponent<Tracked>(counts);
        owner->ForEachComponent([&](Component& component)
        {
            Require(component.GetHandle() == first, "Only the first callback runs before deleting the owner.");
            Require(scene.DestroyActor(ownerHandle), "Delete Actor from its component callback.");
            Require(!scene.IsAlive(ownerHandle) && !owner->IsComponentAlive(first) && owner->GetComponentCount() == 0,
                "Owner deletion logically hides all components immediately.");
            Require(counts.Components == 2 && counts.ActorsDestroyed == 0 && static_cast<Tracked&>(component).Value == 42,
                "Scene borrowing protects both Actor and Component until callback exit.");
        });
        Require(counts.Components == 0 && counts.ActorsDestroyed == 1 && counts.ComponentsGoneBeforeActor && counts.Detached,
            "Scene-owned components die before the derived Actor destructor.");
        const auto secondOwner = scene.CreateActor<CountedActor>(counts);
        (void)scene.FindActor(secondOwner)->AddComponent<Tracked>(counts);
        scene.ForEachActor([&](Actor& actor)
        {
            actor.ForEachComponent([&](Component&)
            {
                Require(scene.DestroyActor(secondOwner), "Delete within nested scene/component iteration.");
            });
            Require(counts.Components == 1 && counts.ActorsDestroyed == 1, "Outer Scene borrow still protects the Actor.");
        });
        Require(counts.Components == 0 && counts.ActorsDestroyed == 2, "Outer Scene boundary releases the nested borrow.");
        const auto constructorOwner = scene.CreateActor<CountedActor>(counts);
        bool rejected = false;
        try
        {
            (void)scene.FindActor(constructorOwner)->AddComponent<DeleteOwnerInConstructor>(scene, constructorOwner);
        }
        catch (const std::logic_error&)
        {
            rejected = true;
        }

        Require(rejected && !scene.IsAlive(constructorOwner) && counts.ActorsDestroyed == 3,
            "Component construction cannot publish into a deleted owner or use freed Actor memory.");
        const auto cleanupOwner = scene.CreateActor<CountedActor>(counts);
        auto* cleanup = scene.FindActor(cleanupOwner);
        (void)cleanup->AddComponent<Tracked>(counts);
        const auto remover = cleanup->AddComponent<DeleteOwnerOnRemoval>(scene, cleanupOwner, requested);
        Require(cleanup->RemoveComponent(remover), "Remove a component whose destructor requests Actor deletion.");
        Require(requested && !scene.IsAlive(cleanupOwner) && counts.Components == 0 && counts.ActorsDestroyed == 4,
            "Owner deletion requested during component cleanup waits for cleanup to finish.");
        const auto throwingOwner = scene.CreateActor<CountedActor>(counts);
        (void)scene.FindActor(throwingOwner)->AddComponent<Tracked>(counts);
        bool visitorFailed = false;
        try
        {
            scene.FindActor(throwingOwner)->ForEachComponent([&](Component&)
            {
                Require(scene.DestroyActor(throwingOwner), "Queue owner removal before throwing.");
                throw std::runtime_error("Component callback failure after owner deletion.");
            });
        }
        catch (const std::runtime_error&)
        {
            visitorFailed = true;
        }

        Require(visitorFailed && !scene.IsAlive(throwingOwner) && counts.Components == 0 && counts.ActorsDestroyed == 5,
            "Exception unwinding releases the owner borrow after component cleanup.");
    }

    void CheckCleanupAndIdentity()
    {
        using namespace libe;
        Counts counts;
        CleanupResult result;
        Actor actor;
        const auto other = actor.AddComponent<Tracked>(counts);
        const auto reentrant = actor.AddComponent<ReentrantCleanup>(actor, other, counts, result);
        Require(actor.RemoveComponent(reentrant), "Remove cleanup probe.");
        Require(result.AddRejected && result.VisitRejected && result.RemoveRejected && actor.IsComponentAlive(other),
            "Component destructors cannot reenter their component storage.");
        alignas(Actor) std::array<std::byte, sizeof(Actor)> storage;
        auto* reused = std::construct_at(reinterpret_cast<Actor*>(storage.data()));
        const auto stale = reused->AddComponent<Tracked>(counts);
        std::destroy_at(reused);
        reused = std::construct_at(reinterpret_cast<Actor*>(storage.data()));
        const auto fresh = reused->AddComponent<Tracked>(counts);
        Require(!reused->IsComponentAlive(stale) && fresh != stale, "Actor address reuse cannot revive component identity.");
        std::destroy_at(reused);
        const Actor empty;
        empty.ForEachComponent([](const Component&)
        {
            throw std::runtime_error("Empty const Actor should not visit components.");
        });
    }

    void CheckCameraComponent()
    {
        using namespace libe;
        Actor owner;
        const Transformf pose
        {
            .Position = Vector3f(1, 2, 3),
            .Rotation = Quaternionf::FromAxisAngle(Vector3f(0, 1, 0), 0.4f),
            .Scale = Vector3f(0, std::numeric_limits<float>::quiet_NaN(), -2),
        };
        owner.SetTransform(pose);
        const Camera optics
        {
            .VerticalFovRadians = 0.8f,
        };
        const auto handle = owner.AddComponent<CameraComponent>(optics);
        auto* camera = owner.FindComponent<CameraComponent>(handle);
        const Type* type = Component::StaticType();
        Require(type->GetBaseType() == Object::StaticType(), "Component reflection identifies its Object base.");
        Require(camera->GetType() == CameraComponent::StaticType() &&
            camera->GetType()->GetBaseType() == type &&
            camera->GetType()->GetFullName().View() == u"libe::CameraComponent",
            "CameraComponent reports its own reflected type and Component base.");
        Require(type->GetNamespace().View() == u"libe" && type->GetName().View() == u"Component" &&
            type->GetFullName().View() == u"libe::Component", "Component reflection names are correct.");
        const auto* assembly = type->GetAssembly();
        bool registered = false;
        for (const Type* member : assembly->GetTypes())
        {
            registered |= member == type;
        }
        Require(assembly->GetName().View() == u"libe.Engine" && registered,
            "Engine assembly contains Component metadata.");
        const RhiViewport viewport
        {
            .Width = 800,
            .Height = 400,
        };
        const auto view = camera->CreateRenderView(viewport);
        const auto independent = optics.CreateRenderView(pose, viewport);
        Require(view.GetViewProjectionMatrix().NearlyEquals(independent.GetViewProjectionMatrix()) && view.GetPosition() == pose.Position,
            "CameraComponent uses only its owner's pose and existing Camera optics.");
        camera->GetCamera().Projection = CameraProjection::Orthographic;
        camera->GetCamera().OrthographicHeight = 4;
        Require(camera->CreateRenderView(viewport).GetProjectionMatrix().NearlyEquals(
            Matrix4x4f::OrthographicRightHanded(8, 4, 0.1f, 1000)), "Camera settings remain editable.");
        bool removedCameraRejected = false;
        owner.ForEachComponent([&](Component& component)
        {
            Require(owner.RemoveComponent(component.GetHandle()), "Remove selected camera during its callback.");
            try
            {
                (void)camera->CreateRenderView(viewport);
            }
            catch (const std::logic_error&)
            {
                removedCameraRejected = true;
            }
        });
        Require(removedCameraRejected && owner.FindComponent(handle) == nullptr,
            "Logically removed camera rejects view creation before physical destruction.");
        Require(view.GetPosition() == pose.Position, "RenderView survives camera component destruction as owned values.");
        CameraComponent detached;
        bool rejected = false;
        try
        {
            (void)detached.CreateRenderView(viewport);
        }
        catch (const std::logic_error&)
        {
            rejected = true;
        }

        Require(rejected, "Detached camera cannot produce an Actor-based view.");
    }
}

int main()
{
    static_assert(std::is_base_of_v<libe::Object, libe::Component>);
    static_assert(!std::is_copy_constructible_v<libe::Component> && !std::is_move_constructible_v<libe::Component>);
    static_assert(sizeof(libe::ComponentHandle) == 16 && libe::ComponentHandle().IsNull());
    static_assert(std::is_same_v<decltype(std::declval<const libe::Actor&>().GetComponent<Tracked>()), const Tracked*>);
    try
    {
        CheckSharedCleanup();
        CheckSharedComponentOwnership();
        CheckOwnershipAndTypes();
        CheckIterationAndExceptions();
        CheckOwnerDeletion();
        CheckCleanupAndIdentity();
        CheckCameraComponent();
        std::cout << "Component and CameraComponent checks passed.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
