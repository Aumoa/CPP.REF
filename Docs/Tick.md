# Frame tick

`FrameTimer` uses `std::chrono::steady_clock` and returns elapsed wall time in
seconds. Engine resets it after initialization and after an idle event wait, so
time spent waiting in a static editor is not delivered as a large simulation
step. Active frames receive the measured time since the previous active frame;
there is no fixed timestep, time scaling, maximum delta, or background worker.

Actor and Component ticks are disabled by default. Override `Tick(float deltaTime)` and call `SetTickEnabled(true)` to opt in. `Engine::GetScene()`
provides access to the engine-owned Scene. Scene delivers the same delta to each
object: an Actor first, followed by its Components, independently of whether the
Actor's own tick is enabled. Enablement is checked immediately before each call.

Scene snapshots actors and their components at the start of the tick. Newly
created objects first tick on the next frame. A removed component or actor is
immediately skipped, including when it removes itself or its owner; destruction
is deferred until callbacks return. Callbacks are single-threaded, exceptions
propagate, and recursive Scene ticks are rejected. Scene rejects negative or
non-finite delta values. The order between actors or between components is not a
scheduling contract.

The engine polls events and renders continuously while a tick is enabled; a
static scene waits for window events. A zero-sized window still ticks, with a
short sleep to avoid a tight loop. Frame pacing and a timed event wait are future
work. There is no guarantee that another thread can wake the event wait or
mutate a Scene: both the window and Scene are main-thread-only.

Run the native integration checks through:

```powershell
dotnet test Source/Tools/BuildTool.Tests/BuildTool.Tests.csproj --filter FullyQualifiedName~TickTests
```
