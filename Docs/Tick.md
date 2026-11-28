# Frame tick

`FrameTimer` uses `std::chrono::steady_clock` and returns elapsed wall time in
seconds. Engine resets it after initialization and after a suspended-window event wait, so
time spent waiting in a minimized editor is not delivered as a large simulation
step. Active frames receive the measured time since the previous active frame;
there is no fixed timestep, time scaling, maximum delta, or background worker.

Actor and Component ticks are disabled by default. Override `Tick(float deltaTime)` and call `SetTickEnabled(true)` to opt in. `Engine::GetScene()`
provides access to the current Scene. Scene delivers the same delta to each
object: an Actor first, followed by its Components, independently of whether the
Actor's own tick is enabled. Enablement is checked immediately before each call.

EditorEngine suspends gameplay ticking in edit mode. Play on the fixed main-window
toolbar, or F5, creates an in-memory play scene and designates it as the Engine's
simulation scene. Both
viewport tabs render that scene during Play. Scene View keeps its editor camera;
Outliner and Properties show the authored objects and disable scene edits. Stop
or F5 discards the play scene, invalidates its object handles, and resumes the
authored preview. The standalone Engine tick still defaults to its root scene.

The initial copy supports plain Actors and Camera, Directional Light, Movement,
Rotator and Static Mesh components. It preserves authored settings and component
attachment order, and shares immutable mesh assets. Custom native and managed
subclasses require an authored-state copy path. The editor rejects unsupported
objects without starting a partial session. Each Play recreates scene instances;
process state such as C++ globals and C# static fields has process lifetime.

To see ticks in the editor, create a Box in the Outliner and attach
RotatorComponent from Properties. The component enables its own tick and turns
its owner at 90 degrees per second around world Y during play.

Scene snapshots actors and their components at the start of the tick. Newly
created objects first tick on the next frame. A removed component or actor is
immediately skipped, including when it removes itself or its owner; destruction
is deferred until callbacks return. Callbacks are single-threaded, exceptions
propagate, and recursive Scene ticks are rejected. Scene rejects negative or
non-finite delta values. The order between actors or between components is not a
scheduling contract.

Actor.Tick and Component.Tick have generated virtual bindings. C# subclasses can override
`public override void Tick(float deltaTime)` and opt in with `TickEnabled = true`.
Scene.CreateActor<T>() and Actor.AddComponent<T>() construct and attach these script types;
the native Scene tick invokes their CLR overrides. `base.Tick(deltaTime)` calls the effective
native implementation, including inherited native overrides, without callback recursion.
Callbacks retain the existing destruction/borrow contract, and managed exceptions return
through the checked ABI with their original identity. These callbacks are synchronous and
owner-thread-only; no additional tick scheduler is introduced.

Scene dispatch requires an active Actor. Deactivation suppresses the Actor and its components without changing their TickEnabled flags. Reactivation uses the retained flags. The engine polls events and renders continuously while visible, even when no
gameplay tick is enabled. There is no engine sleep or fixed frame-rate ceiling; measured delta includes
rendering and presentation. D3D12 presents with sync interval zero, Vulkan prefers supported IMMEDIATE then
MAILBOX then FIFO, and Metal disables displaySyncEnabled. Surface/compositor limits
can still apply, and GPU-completion waits protect resources rather than impose a
fixed frame duration.
At zero drawable extent the engine returns to an OS event wait, even with tickable
objects, and resumes simulation with a reset FrameTimer rather than a large delta.
A general scheduler and timed event wait remain future work. There is no guarantee that another thread can wake the event wait or
mutate a Scene: both the window and Scene are main-thread-only.

Run the native integration checks through:

```powershell
dotnet test Source/Tools/BuildTool.Tests/BuildTool.Tests.csproj --filter FullyQualifiedName~NativeRuntimeTests
```
