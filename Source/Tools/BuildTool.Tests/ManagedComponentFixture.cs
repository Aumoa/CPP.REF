namespace BuildTool.Tests;

internal static class ManagedComponentFixture
{
    public const string Header = """
        #pragma once
        #include "Actor.h"
        #include "Component.h"
        #include "WeakPtr.h"
        #include <stdexcept>
        #include "ManagedComponents.generated.h"

        namespace libe::tests
        {
            LIBECLASS()
            class SampleComponent : public Component
            {
                LIBEGBODY()
            public:
                SampleComponent() = default;

                LIBEFUNCTION()
                bool HasOwner() const noexcept
                {
                    return GetOwner() != nullptr;
                }
            };

            LIBECLASS()
            class DerivedComponent final : public SampleComponent
            {
                LIBEGBODY()
            };

            LIBECLASS()
            class OtherComponent final : public Component
            {
                LIBEGBODY()
            };

            LIBECLASS()
            class NeedsArguments final : public Component
            {
                LIBEGBODY()
            public:
                explicit NeedsArguments(int)
                {
                }
            };

            LIBECLASS()
            class AbstractComponent : public Component
            {
                LIBEGBODY()
            public:
                virtual void Execute() = 0;
            };

            LIBECLASS()
            class FailingComponent final : public Component
            {
                LIBEGBODY()
            public:
                FailingComponent()
                {
                    throw std::runtime_error("component constructor failed");
                }
            };

            LIBECLASS()
            class Control final : public Object
            {
                LIBEGBODY()
            public:
                inline static WeakPtr<Actor> Target;

                LIBEFUNCTION()
                void SetTarget(SharedRef<Actor> actor)
                {
                    Target = actor;
                }
            };

            LIBECLASS()
            class DestroyingComponent final : public Component
            {
                LIBEGBODY()
            public:
                DestroyingComponent()
                {
                    auto actor = Control::Target.Lock();
                    actor.Destroy();
                    Control::Target.Reset();
                }
            };
        }
        """;

    public const string Script = """
        using libe;

        namespace libe.Tests;

        public static class ComponentProbe
        {
            private sealed class UnregisteredComponent : SampleComponent
            {
            }

            private static void Require(bool value, string message)
            {
                if (!value)
                {
                    throw new InvalidOperationException(message);
                }
            }

            private static void Reject<T>(Action action) where T : Exception
            {
                try
                {
                    action();
                }
                catch (T)
                {
                    return;
                }
                throw new InvalidOperationException("Expected " + typeof(T).Name);
            }

            public static void Start()
            {
                using var actor = new Actor();
                Require(actor.GetComponent<SampleComponent>() is null, "Missing component must be null.");
                var type = typeof(DerivedComponent);
                using var first = actor.AddComponent<DerivedComponent>();
                Require(first.HasOwner() && ReferenceEquals(first, actor.GetComponent<DerivedComponent>()), "Addition must attach and preserve wrapper identity.");
                Require(ReferenceEquals(first, actor.GetComponent<SampleComponent>()) &&
                    ReferenceEquals(first, actor.GetComponent<Component>()), "Base queries must find derived components.");
                using var second = actor.AddComponent(type);
                Require(second is DerivedComponent && !ReferenceEquals(first, second), "Runtime AddComponent must create distinct instances.");
                Require(ReferenceEquals(first, actor.GetComponent<SampleComponent>()), "Query must return the first matching component.");
                Require(actor.GetComponent<OtherComponent>() is null && actor.GetComponent<NeedsArguments>() is null,
                    "Queries must not construct missing types.");
                Reject<NativeException>(() => actor.AddComponent<NeedsArguments>());
                Reject<NativeException>(() => actor.AddComponent<AbstractComponent>());
                Reject<NativeException>(() => actor.AddComponent<FailingComponent>());
                Reject<NativeException>(() => actor.AddComponent<Component>());
                Reject<NativeException>(() => actor.AddComponent(typeof(Actor)));
                Reject<NativeException>(() => actor.GetComponent(typeof(Actor)));
                Reject<ArgumentException>(() => actor.GetComponent(typeof(string)));
                Reject<ArgumentNullException>(() => actor.GetComponent(null!));
                Reject<ArgumentException>(() => actor.AddComponent<UnregisteredComponent>());
                Require(ReferenceEquals(first, actor.GetComponent<Component>()), "Failed construction cannot alter the registry.");
                first.Dispose();
                using var recreated = actor.GetComponent<DerivedComponent>()!;
                Require(!ReferenceEquals(first, recreated) && recreated.HasOwner(), "Actor ownership must survive wrapper disposal.");
                Require(Object.Destroy(recreated) && !recreated.IsAlive, "Direct destruction must remove the component.");
                Require(ReferenceEquals(second, actor.GetComponent<SampleComponent>()), "Lookup must skip destroyed components.");
                actor.ClearComponents();
                Require(!second.IsAlive && actor.GetComponent<Component>() is null, "Clear must invalidate and remove all components.");
                using var afterClear = actor.AddComponent<SampleComponent>();
                Object.Destroy(actor);
                Require(!afterClear.IsAlive, "Actor destruction must invalidate retained children.");
                Reject<NativeException>(() => actor.GetComponent<Component>());

                using var invalidatedOwner = new Actor();
                using var control = new Control();
                control.SetTarget(invalidatedOwner);
                Reject<NativeException>(() => invalidatedOwner.AddComponent<DestroyingComponent>());
                Require(!invalidatedOwner.IsAlive, "Constructor-driven owner destruction must reject insertion safely.");
            }
        }
        """;
}
