namespace BuildTool.Tests;

internal static class ManagedComponentFixture
{
    public const string Header = """
        #pragma once
        #include "Actor.h"
        #include "Component.h"
        #include "Scene.h"
        #include "SceneEvents.generated.h"
        #include "WeakPtr.h"
        #include <stdexcept>
        #include "ManagedComponents.generated.h"

        namespace libe::tests
        {
            LIBECLASS()
            class SampleActor : public Actor
            {
                GENERATED_BODY()
            public:
                LIBEFUNCTION()
                virtual void Tick(float deltaTime) override
                {
                    m_nativeTime += deltaTime;
                }

                LIBEFUNCTION(Property)
                float GetNativeTime() const noexcept
                {
                    return m_nativeTime;
                }

                LIBEFUNCTION()
                bool HasScene() const noexcept
                {
                    return GetScene() != nullptr;
                }

            private:
                float m_nativeTime = 0;
            };

            LIBECLASS()
            class InheritedActor : public SampleActor
            {
                GENERATED_BODY()
            public:
                virtual void Tick(float deltaTime) override
                {
                    SampleActor::Tick(deltaTime * 3);
                }
            };

            LIBECLASS()
            class FailingActor final : public Actor
            {
                GENERATED_BODY()
            public:
                FailingActor()
                {
                    throw std::runtime_error("actor constructor failed");
                }
            };

            LIBECLASS()
            class AbstractActor : public Actor
            {
                GENERATED_BODY()
            public:
                virtual void Execute() = 0;
            };

            LIBECLASS()
            class ParameterizedActor final : public Actor
            {
                GENERATED_BODY()
            public:
                explicit ParameterizedActor(int)
                {
                }
            };

            LIBECLASS()
            class SampleComponent : public Component
            {
                GENERATED_BODY()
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
                GENERATED_BODY()
            };

            LIBECLASS()
            class OtherComponent final : public Component
            {
                GENERATED_BODY()
            };

            LIBECLASS()
            class NeedsArguments final : public Component
            {
                GENERATED_BODY()
            public:
                explicit NeedsArguments(int)
                {
                }
            };

            LIBECLASS()
            class AbstractComponent : public Component
            {
                GENERATED_BODY()
            public:
                virtual void Execute() = 0;
            };

            LIBECLASS()
            class FailingComponent final : public Component
            {
                GENERATED_BODY()
            public:
                FailingComponent()
                {
                    throw std::runtime_error("component constructor failed");
                }
            };

            LIBECLASS()
            class Control final : public Object
            {
                GENERATED_BODY()
            public:
                struct Incompatible : events::Progress
                {
                    static constexpr int Schema = events::Progress::Schema ^ 1;
                };

                LIBEFUNCTION()
                void CheckEvents(SharedRef<Scene> scene)
                {
                    const events::Progress value{-7, 0.375f, true};
                    for (int play = 0; play < 2; ++play)
                    {
                        scene->BeginPlay();
                        try
                        {
                            scene->Publish(Incompatible{});
                            throw std::runtime_error("Incompatible scene event accepted.");
                        }
                        catch (const std::invalid_argument&)
                        {
                            // Rejection must leave this listener usable.
                        }
                        if (scene->Publish(value) != 1)
                        {
                            throw std::runtime_error("Expected one listener per Play.");
                        }
                        scene->EndPlay();
                        if (scene->Publish(value) != 0)
                        {
                            throw std::runtime_error("Listener survived Stop.");
                        }
                    }
                }

                inline static WeakPtr<Actor> Target;
                inline static WeakPtr<Scene> SceneTarget;

                LIBEFUNCTION()
                void SetTarget(SharedRef<Actor> actor)
                {
                    Target = actor;
                }

                LIBEFUNCTION()
                void SetSceneTarget(SharedRef<Scene> scene)
                {
                    SceneTarget = scene;
                }
            };

            LIBECLASS()
            class DestroyingActor final : public Actor
            {
                GENERATED_BODY()
            public:
                DestroyingActor()
                {
                    auto scene = Control::SceneTarget.Lock();
                    scene.Destroy();
                    Control::SceneTarget.Reset();
                }
            };

            LIBECLASS()
            class DestroyingComponent final : public Component
            {
                GENERATED_BODY()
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

        public partial class SampleActor
        {
            public void TickActorBase(float deltaTime)
            {
                base.Tick(deltaTime);
            }
        }

        public static class ComponentProbe
        {
            public class ScriptComponent : SampleComponent
            {
                public float Elapsed;
                public override void Tick(float deltaTime)
                {
                    base.Tick(deltaTime);
                    Elapsed += deltaTime;
                }
            }

            public sealed class OtherScriptComponent : SampleComponent
            {
            }

            public sealed class MissingScriptComponent : SampleComponent
            {
            }

            public sealed class DirectScriptComponent : Component
            {
            }

            public sealed class NoOverrideActor : InheritedActor
            {
            }

            public class ScriptActor : InheritedActor
            {
                public float Elapsed;
                public override void Tick(float deltaTime)
                {
                    base.Tick(deltaTime);
                    Elapsed += deltaTime;
                }
            }

            public sealed class ScriptLeafActor : ScriptActor
            {
                public override void Tick(float deltaTime)
                {
                    base.Tick(deltaTime * 2);
                }
            }

            public sealed class ThrowingActor : SampleActor
            {
                public static readonly ArgumentException Failure = new("script tick failure");
                public override void Tick(float deltaTime)
                {
                    throw Failure;
                }
            }

            public sealed class SelfDestroyingActor : SampleActor
            {
                public override void Tick(float deltaTime)
                {
                    Object.Destroy(this);
                }
            }

            public sealed class FailingScriptActor : ScriptActor
            {
                public static readonly ArgumentException Failure = new("script constructor failure");
                public FailingScriptActor()
                {
                    throw Failure;
                }
            }

            public sealed class DestroySceneInConstructor : ScriptActor
            {
                public static Scene? Target;
                public DestroySceneInConstructor()
                {
                    Object.Destroy(Target);
                }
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

            private sealed class ScriptButton : Button
            {
                public int Clicks;
                public override void OnClicked()
                {
                    ++Clicks;
                }
            }

            private sealed class ScriptCheckBox : CheckBox
            {
                public bool LastValue;
                public override void OnCheckedChanged(bool value)
                {
                    LastValue = value;
                }
            }

            private static void CheckSlateLayoutBindings()
            {
                using var button = new ScriptButton();
                using var spacer = new Spacer();
                spacer.SetSize(40, 16);
                button.AddChild(spacer);
                Require(button.Activate() && button.Clicks == 1,
                    "Native button activation must reach the C# override.");
                button.Enabled = false;
                Require(!button.Activate() && button.Clicks == 1,
                    "Disabled button activation must not invoke callbacks.");
                using var checkBox = new ScriptCheckBox();
                Require(checkBox.Activate() && checkBox.Checked && checkBox.LastValue,
                    "Inherited native activation must toggle and invoke the managed change callback.");
                using var slider = new Slider();
                slider.Value = 0.75f;
                Require(slider.Value == 0.75f, "Slider values must cross generated bindings.");
                slider.SetRange(-1f, 1f, 0.25f);
                slider.Value = -0.6f;
                Require(slider.Value == -0.5f, "Slider must snap managed real values to its configured step.");
                using var intSlider = new IntSlider();
                intSlider.SetRange(int.MinValue, int.MaxValue, 1);
                intSlider.Value = int.MaxValue - 1;
                Require(intSlider.Value == int.MaxValue - 1, "IntSlider must preserve the entire signed integer range.");

                using var column = new VerticalBox
                {
                    Spacing = 4,
                };
                using var row = new HorizontalBox();
                using var overlay = new Overlay();
                using var splitter = new Splitter
                {
                    Horizontal = false,
                    Ratio = 0.25f,
                };
                splitter.SetMinimumSizes(16, 24);
                using var grid = new UniformGridPanel();
                using var box = new SizeBox();
                box.SetSizeOverride(50, -1);
                grid.AddChild(box);
                grid.SetSlot(box, 1, 0, 2, 1);
                overlay.AddChild(grid);
                overlay.SetSlot(grid, SlateAlignment.Center, SlateAlignment.Fill, 2, 0);
                column.AddStretchChild(row, 1);
                row.AddChild(overlay);
                if (!ReferenceEquals(row.DetachChild(overlay), overlay) ||
                    !ReferenceEquals(splitter.AddChild(overlay), overlay) ||
                    column.Spacing != 4 || splitter.Horizontal || splitter.Ratio != 0.25f)
                {
                    throw new InvalidOperationException("Slate layout widget bindings failed.");
                }

                splitter.ClearChildren();
                if (overlay.IsAlive)
                {
                    throw new InvalidOperationException("Clearing layout children did not invalidate the child.");
                }
            }

            public sealed class Receiver : SceneEventActor
            {
                public int Calls { get; private set; }

                public override void BeginPlay()
                {
                    Listen<Events.Progress>(value =>
                    {
                        Require(value == new Events.Progress(-7, 0.375f, true), "Wrong event fields.");
                        ++Calls;
                    });
                }
            }

            public static void Start()
            {
                using (var scene = new Scene())
                using (var receiver = scene.CreateActor<Receiver>())
                using (var eventControl = new Control())
                {
                    eventControl.CheckEvents(scene);
                    Require(receiver.Calls == 2, "Event delivery did not reset between plays.");
                }
                CheckScene();
                CheckScriptTick();
                CheckSlateLayoutBindings();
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
                using (var script = actor.AddComponent<ScriptComponent>())
                {
                    Require(script.HasOwner() && ReferenceEquals(script, actor.GetComponent<ScriptComponent>()),
                        "C# component creation/query must attach and preserve the exact CLR type.");
                }
                Require(ReferenceEquals(first, actor.GetComponent<Component>()), "Failed construction cannot alter the registry.");
                first.Dispose();
                using var recreated = actor.GetComponent<DerivedComponent>()!;
                Require(!ReferenceEquals(first, recreated) && recreated.HasOwner(), "Actor ownership must survive wrapper disposal.");
                Require(Object.Destroy(recreated) && !recreated.IsAlive, "Direct destruction must remove the component.");
                Require(ReferenceEquals(second, actor.GetComponent<SampleComponent>()), "Lookup must skip destroyed components.");
                actor.ClearComponents();
                Require(!second.IsAlive && actor.GetComponent<Component>() is null, "Clear must invalidate and remove all components.");
                using var afterClear = actor.AddComponent<SampleComponent>();
                Require(Object.Destroy(actor), "Destroy must succeed on a live Actor.");
                Require(!afterClear.IsAlive, "Actor destruction must invalidate retained children.");
                Reject<ObjectDisposedException>(() => actor.GetComponent<Component>());

                using var invalidatedOwner = new Actor();
                using var control = new Control();
                control.SetTarget(invalidatedOwner);
                Reject<NativeException>(() => invalidatedOwner.AddComponent<DestroyingComponent>());
                Require(!invalidatedOwner.IsAlive, "Constructor-driven owner destruction must reject insertion safely.");
            }

            private static void CheckScene()
            {
                using var scene = new Scene();
                using var otherScene = new Scene();
                using var actor = scene.CreateActor<SampleActor>();
                using var defaultActor = scene.CreateActor();
                using var runtimeActor = scene.CreateActor(typeof(SampleActor));
                Require(actor.HasScene() && runtimeActor is SampleActor typed && typed.HasScene(),
                    "Generic and runtime creation must attach and return the mapped Actor type.");
                Require(!otherScene.DestroyActor(actor) && !scene.DestroyActor(null),
                    "Foreign and null Actors must not be removed.");
                Reject<NativeException>(() => scene.CreateActor(typeof(Component)));
                Reject<ArgumentNullException>(() => scene.CreateActor(null!));
                using (var script = scene.CreateActor<ScriptActor>())
                {
                    Require(script.HasScene(), "A C# Actor must attach to its Scene.");
                }
                Reject<NativeException>(() => scene.CreateActor<FailingActor>());
                Reject<NativeException>(() => scene.CreateActor<AbstractActor>());
                Reject<NativeException>(() => scene.CreateActor<ParameterizedActor>());
                Require(actor.HasScene() && defaultActor.IsAlive && runtimeActor.IsAlive,
                    "Failed creation must preserve existing Actors.");

                using var child = actor.AddComponent<SampleComponent>();
                using var foreignChild = defaultActor.AddComponent<SampleComponent>();
                Require(!actor.RemoveComponent(foreignChild) && !actor.RemoveComponent(null),
                    "Foreign and null Components must not be removed.");
                Require(actor.RemoveComponent(child) && !child.IsAlive,
                    "RemoveComponent must invalidate retained wrappers.");
                using var retainedChild = actor.AddComponent<SampleComponent>();
                Require(scene.DestroyActor(actor) && !actor.IsAlive && !retainedChild.IsAlive,
                    "DestroyActor must invalidate the Actor and its Components.");
                scene.Clear();
                Require(!defaultActor.IsAlive && !runtimeActor.IsAlive && !foreignChild.IsAlive,
                    "Scene.Clear must invalidate all remaining children.");
                scene.Clear();
                using var afterClear = scene.CreateActor<SampleActor>();
                Require(Object.Destroy(scene), "Destroy must succeed on a live Scene.");
                Require(!afterClear.IsAlive, "Scene destruction must invalidate runtime-created Actors.");
                Reject<ObjectDisposedException>(() => scene.CreateActor<SampleActor>());

                using var invalidatedScene = new Scene();
                using var control = new Control();
                control.SetSceneTarget(invalidatedScene);
                Reject<NativeException>(() => invalidatedScene.CreateActor<DestroyingActor>());
                Require(!invalidatedScene.IsAlive,
                    "Constructor-driven Scene destruction must reject registration safely.");
            }

            private static void CheckScriptTick()
            {
                using var scene = new Scene();
                var actor = scene.CreateActor<ScriptLeafActor>();
                using var native = actor.AddComponent<SampleComponent>();
                using var other = actor.AddComponent<OtherScriptComponent>();
                var component = (ScriptComponent)actor.AddComponent(typeof(ScriptComponent));
                Require(ReferenceEquals(component, actor.GetComponent(typeof(ScriptComponent))) &&
                    actor.GetComponent(typeof(OtherScriptComponent)) == other,
                    "CLR subtype queries must skip native and sibling components sharing the same native base.");
                Require(ReferenceEquals(native, actor.GetComponent<SampleComponent>()),
                    "Mapped base queries retain native slot order.");
                actor.TickEnabled = true;
                component.TickEnabled = true;
                scene.Tick(0.25f);
                Require(actor.Elapsed == 0.5f && actor.NativeTime == 1.5f && component.Elapsed == 0.25f,
                    "Native Scene.Tick must call inherited and multi-level CLR overrides with deltaTime and the effective native base body.");
                actor.TickActorBase(7.0f);
                Require(actor.Elapsed == 0.5f && actor.NativeTime == 1.5f,
                    "An explicit base call in a mapped CLR class must select that native ancestor, bypassing native and CLR derived overrides.");
                actor.TickEnabled = false;
                component.TickEnabled = false;
                scene.Tick(1.0f);
                Require(actor.Elapsed == 0.5f && component.Elapsed == 0.25f, "Disabled objects must not tick.");
                Reject<NativeException>(() => scene.AddActor(actor));
                Reject<NativeException>(() => actor.AttachComponent(component));
                Require(actor.GetComponent<MissingScriptComponent>() is null, "Missing CLR subtype queries must return null.");
                using var direct = actor.AddComponent<DirectScriptComponent>();
                Require(ReferenceEquals(direct, actor.GetComponent<DirectScriptComponent>()),
                    "A C# subclass may use the protected native Component constructor through its proxy.");
                using (var plain = scene.CreateActor<NoOverrideActor>())
                {
                    plain.TickEnabled = true;
                    scene.Tick(0.5f);
                    Require(plain.NativeTime == 1.5f, "A C# subclass without an override must use the effective native implementation.");
                }
                try
                {
                    scene.CreateActor<FailingScriptActor>();
                    throw new InvalidOperationException("Expected the original constructor exception.");
                }
                catch (ArgumentException error) when (ReferenceEquals(error, FailingScriptActor.Failure))
                {
                }
                using (var failing = scene.CreateActor<ThrowingActor>())
                {
                    failing.TickEnabled = true;
                    try
                    {
                        scene.Tick(0.1f);
                        throw new InvalidOperationException("Expected the original callback exception.");
                    }
                    catch (ArgumentException error) when (ReferenceEquals(error, ThrowingActor.Failure))
                    {
                    }
                }
                using var dying = scene.CreateActor<SelfDestroyingActor>();
                using var child = dying.AddComponent<ScriptComponent>();
                dying.TickEnabled = true;
                child.TickEnabled = true;
                scene.Tick(0.1f);
                Require(!dying.IsAlive && !child.IsAlive && child.Elapsed == 0,
                    "Actor destruction during a CLR Tick must invalidate children and skip their callbacks safely.");
                actor.Dispose();
                Require(!component.IsAlive, "Disposing a script Actor must destroy native-owned script Components.");
                component.Dispose();
                using var invalidated = new Scene();
                DestroySceneInConstructor.Target = invalidated;
                Reject<ObjectDisposedException>(() => invalidated.CreateActor<DestroySceneInConstructor>());
                DestroySceneInConstructor.Target = null;
                Require(!invalidated.IsAlive, "C# construction that invalidates its owner must reject attachment safely.");
            }
        }
        """;
}
