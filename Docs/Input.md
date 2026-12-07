# Platform events and frame input

`PlatformApplication` converts Win32, X11 and AppKit input into ordered
`PlatformEvent` values. `TakeEvents()` transfers the accumulated queue and
clears it; events are not discarded between OS event pumps. Window creation can
also generate events. On Windows, callback allocation failures are recorded and
reported from the event pump rather than escaping an OS callback. Event
processing and window operations are main-thread-only.

The current event variants cover logical keys (including left/right modifiers),
key repeat, Unicode scalar text, client mouse coordinates, five mouse buttons,
wheel, focus, resize, and close. Unknown keys are currently omitted. Text is
separate from key events: Windows decodes UTF-16 `WM_CHAR` surrogate pairs;
X11 uses an input context and `Xutf8LookupString` where available, with a basic
lookup fallback. This is committed text only. IME composition/preedit, platform
text-service lifecycle and full international input verification remain future
work. The key list is not yet exhaustive and mouse events do not currently carry
modifier snapshots. No input timestamps or multi-window identifiers are exposed.

`InputState::BeginFrame()` clears transient flags and deltas; `Apply()` consumes
events in order. Held keys/buttons persist. A press and release in one frame
set both edge flags even though the final state is up. The first pointer position
establishes a baseline; subsequent motion and wheel deltas accumulate. Focus loss
clears held inputs and records releases, and invalidates the pointer baseline.
Raw events preserve order and text separately from the derived frame state. Native
wheel events carry the pointer position in client backing pixels at the time of
the event. Precise scrolling carries logical distance, while a regular wheel
reports steps and their fractions. Slate uses the event position for hit testing.

Engine pumps the OS, takes the queue, updates its input state, then invokes the
optional `Engine::InputHandler` synchronously before routing input and ticking the
Scene. The handler receives a span valid only during the call and the current raw
state, and returns independent keyboard/mouse capture flags. A future GUI can
feed the events to its backend and return its capture decision here. The handler
must not reenter the Engine or mutate the window during event processing. It is
cleared on shutdown. Close events are delivered to the handler before Tick
returns false.

`InputRouter` suppresses captured keyboard input and reports mouse availability.
Keys/buttons held while captured remain suppressed until they are released, even
if capture ends first. `Engine::GetRoutedInput()` exposes the latest routed keyboard and mouse
availability for other consumers.
This is a coarse input boundary, not a general event propagation or per-widget
focus system. GUI event translation and rendering remain future work. There is
also no timed event wait yet: a GUI animation will need to request wakeups before
the engine can sleep indefinitely.

Test frame ordering, focus and capture with:

```powershell
dotnet test Source/Tools/BuildTool.Tests/BuildTool.Tests.csproj --filter FullyQualifiedName~NativeRuntimeTests
```

Run `Scripts/BuildEditor.ps1 -Platform Windows -SmokeTest` or `-Platform Linux`
for real window input, camera movement, rendering and idle validation.
