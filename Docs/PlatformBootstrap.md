# Platform and editor bootstrap

## Desktop module boundaries

```text
EditorEngine (or a runtime product)
    -> Launch -> Engine -> selected WindowsPlatform, LinuxPlatform or MacOSPlatform
          |         |                     |
          +---------+------> Platform <---+
                                 |
                                Core
```

`Platform` is a header-only Runtime module containing the common `WindowDesc`, `PlatformApplication`, and `PlatformProcess` contracts. It has no OS headers or dependency on a concrete backend. Each backend publicly depends on Platform and supplies the same platform API symbols. Engine publicly depends on Platform and privately selects exactly one backend from `BuildContext.Platform`. Launch privately depends on Engine and publicly exposes the Platform contract. EditorEngine only depends on Launch. Runtime modules never depend on Editor modules.

`MacOSPlatform` supplies the same contracts using Cocoa and can be linked independently. Its borrowed Cocoa surface handle is the content NSView, and its extent and mouse coordinates use backing pixels. The backend handles window, keyboard, committed text, mouse, focus, resize and close events; marked IME composition is not exposed by the current event contract. Engine selects MacOSPlatform and RenderCore selects MetalRhi on macOS arm64. The editor uses the same Script workspace with a resizable viewport. The native executable is not yet packaged as an app bundle.

Games can opt into `GameViewport.MouseLookMode = MouseLookMode.ClickToCapture`.
An unhandled left press hides the cursor and begins relative motion without
dispatching that press to gameplay. Further left presses reach gameplay, and the
game reads vertical scroll with `ConsumeMouseLookWheelDelta()`. Escape releases
the pointer while preserving held movement keys. Losing window focus also
releases the pointer and clears pressed keys. Editor Scene View and games using
`MouseLookEnabled` retain the right-button drag behavior.

On a Mac with a logged-in graphical session, opt into the Cocoa platform smoke test with `LIBE_MACOS_GUI_TEST=1 dotnet test Source/Tools/BuildTool.Tests/BuildTool.Tests.csproj --filter FullyQualifiedName~MacOSPlatformOpensWindowAndProcessesEvents`. The test opens a real window, injects a key, observes committed text and resize, waits for a native close request and checks process exit. Without macOS or the opt-in it reports Skipped. It is not a graphics or Metal test. Platform event enqueueing wakes a blocked Cocoa wait when native callbacks produce events, including timer-driven close requests; test callers do not inject an extra wake event.

This uses static link-time implementation selection, rather than a virtual interface, runtime platform switch, plugin registry, or factory. `PlatformApplication` owns one opaque state allocation per open window; calls are ordinary nonvirtual function calls. OS state stays in the backend source files. Do not claim every abstraction has literally zero overhead: inline small pure helpers where useful, and measure hot paths before introducing more elaborate dispatch. The window/message APIs already cross an OS boundary.

Wrap reusable platform operations when the OS differences matter. `PlatformProcess::GetExecutablePath()` resolves the actual running executable rather than relying on the current directory; Windows uses the module filename, and Linux uses `/proc/self/exe`. `WriteError()` writes to stderr, and additionally to the Windows debugger. Keep standard portable facilities such as chrono and smart pointers directly available; do not introduce speculative Platform wrappers for every standard-library type.

Platform resources use ordinary C++ RAII. They do not inherit Object or pretend that reflection, bindings, or managed ownership already exist. Do not leak Win32 or X11 types into common headers.

## Application lifecycle

On desktop, a PlatformApplication owns one resizable top-level window and is confined to the main thread. `OpenWindow()` creates it, `PollEvents()` drains pending OS events, `WaitForEvents()` waits without spinning, and `CloseWindow()` releases it. Calling Poll/Wait without an open window returns false. Opening a second window on the same application is rejected. Destruction and explicit close both release the native window and display connection. Initialization failures unwind through RAII.

Windows registers a window class and uses a Win32 message procedure. A close request ends the engine loop, after which shutdown destroys the window. Linux opens an X11 connection and uses WM_PROTOCOLS/WM_DELETE_WINDOW for a normal window-manager close. It publishes the UTF-8 title and process ID, and waits on the X connection when idle. No display produces an explanatory error and exit code 1.

Engine opens the window, then initializes the selected RHI device, graphics queue and swapchain using a borrowed WindowSurface. It closes the window if graphics initialization fails, and destroys the swapchain before the device and window. See [RHI initialization](Graphics.md). Engine keeps Initialize, Tick, and Shutdown separate. The [editor redraw policy](Graphics.md#editor-redraws) keeps static windows idle and renders PIE continuously without an engine frame-rate cap. The owner thread uses a bounded native event wait when all visible windows are idle. OS repaint notifications are coalesced separately from input. Windows uses DXGI sync interval zero; Vulkan prefers supported IMMEDIATE, then MAILBOX, then FIFO; macOS disables Metal layer display synchronization. At zero drawable extent it waits for window events and resets the simulation timer on resume; this is not a general frame scheduler. Mobile display callbacks drive the same simulation and frame capture on every drawable frame. A native Wayland implementation is not present; WSLg displays the X11 backend through its X server integration.

Launch owns the native entry points, common startup/engine loop, and exception-to-exit-code boundary. Windows GUI targets select `Launch/Entry/Windows/Main.cpp` (wWinMain); Windows console targets, Linux and macOS select `Launch/Entry/Console/Main.cpp` (main). Its rules use both `BuildContext.Platform` and `BuildContext.OutputKind`, rather than checking a product name.

Launch forwards UTF-8 application arguments to managed startup through `ScriptApplication.Arguments`. Editor startup accepts `--project <game manifest>`, opens the manifest and stores its identity and directory before installing the workspace. An editor launched without a project still opens the bootstrap workspace.

The editor publishes File, Edit, Actor and Window to Win32, AppKit or GTK 3
on X11. Native selections reach the editor as platform command events.
On Linux, GTK 3 is loaded when the editor installs the menu and its X11
menu bar takes the top strip of the client area. A GTK initialization
failure is logged and the editor continues to open.

`Launch.h` declares `GetApplicationDesc()`. Exactly one product module implements it. The descriptor provides the window definition and an optional Configure callback that runs after Engine initializes. EditorEngine uses that callback to mount the workspace submitted by its C# startup. Launch invokes the product through the shared contract and has no dependency on the editor module.

The Target's `entryModule` remains the product module (`libe.EditorEngine`), preserving executable output ownership and Target-file IDE placement. Launch is a reusable Runtime dependency. Its `LinkWholeArchive` rule retains the archive's native entry functions with standard CRT initialization intact. The window opens at 1280x720. It uses `libeEngine Editor` by default and `<Project Name> - Editor` after managed startup opens a game manifest. Managed startup supplies the title through `ScriptApplication.WindowTitle` before native window creation. The editor supports scene rendering, widgets, input and multiple windows. Per-window DPI selection and coordinate handling are described in [SlateCore.md](SlateCore.md#window-dpi). Native Wayland remains future work.

## Shared player session

A native game selects `libe.Launch` and `libe.Engine` in its module rules. Its
[configuration callback](../Samples/SharedScene/Source/Runtime/Game/Private/Main.cpp)
can customize `engine.GetScene()` and configure rendering on every platform.

```cpp
libe::ApplicationDesc libe::GetApplicationDesc()
{
    return ApplicationDesc
    {
        .Configure = sample::Configure,
    };
}
```

After graphics initialization the player loads the first GUID in
`GameContent/Scenes.txt`, calls `Configure(Engine&)` once and starts play on the
resulting scene. An absent or empty list leaves the fresh scene in place.
The player session ends play at teardown. On mobile,
the first drawable starts the session. Display callbacks apply input, advance
simulation, capture the same RenderViews and draw lists as desktop, and submit
synchronously through WindowRenderer. The first active touch drives the existing
left pointer path. Suspension cancels capture and resets elapsed time.

The Engine and scene live across surface loss and backgrounding within a session.
The next drawable rebuilds GPU resources. Activity or controller destruction ends
the session. Process restart creates new game state.

The player resolves `GameContent` and `Shaders` under a single root. Desktop uses
the executable directory and iOS reads the signed bundle's `Content` directory.
Android stores both trees under APK `assets/` and uses `Content.txt` to extract
them into the app's private `files/libe-player` directory on activity creation.
This requires an extra copy on disk and synchronous startup I/O. It replaces
the extracted files to avoid indexing stale assets after an update. Returning
to the same activity reuses the scene without repeating extraction.

## Android native activity

An Android `WindowedExecutable` can depend on `libe.Launch` and implement
`GetApplicationDesc()` as in [MobileSmoke](../Samples/MobileSmoke/Source/Runtime/Game/Private/Main.cpp).
Launch exports `ANativeActivity_onCreate` in `libmain.so`. The native-only graph
of this low-level probe uses AndroidPlatform and VulkanRhi directly. It omits Engine,
managed bindings, scene staging and simulation.

For probes that omit Engine, both mobile platforms call `ApplicationDesc.CreateRenderer(RhiDevice&)` once
per device initialization. The returned `RenderFrame` can capture a pipeline
for that device. Each synchronous call to `render(swapchain, surface, frame)`
borrows all three arguments, begins a frame, draws and presents. Launch releases the callback before
shutting down the swapchain and device. Resizing alone keeps the pipeline.

`MobileFrame.DeltaSeconds` measures elapsed time between draws with a steady clock.
The first draw after startup, suspension or loss of drawable extent reports zero.
`MobileFrame.Touches` borrows the ordered changes since the preceding draw,
including both ends of a tap between frames. Each contact gets an opaque ID
from `Began` through `Moved` to `Ended` or `Canceled`. Positions are drawable
pixels measured right and down from the top left. Suspension cancels active
contacts for the next draw. Renderer teardown discards pending events and
resets timing. The new renderer starts with no active contacts.

Each activity holds its own state on the Android main thread. AndroidPlatform
borrows the window and asset manager and reads the current drawable pixel size
and density. Resume and window creation can arrive in either order. Launch draws
only while resumed with a nonzero surface. It handles explicit redraws and keeps
at most one [Choreographer](https://developer.android.com/ndk/reference/group/choreographer)
callback pending for the next frame. A pending callback after destruction releases
its request without accessing the activity. Pause suppresses draws and reposts.
Stop releases the renderer, swapchain and device,
which the next draw recreates. Window destruction releases graphics before
detaching the handle, synchronously within the
[NDK callback](https://developer.android.com/ndk/reference/struct/a-native-activity-callbacks).
Activity destruction also detaches any remaining input queue. Back can finish
the activity. Launch translates touchscreen motion using pointer IDs and
finishes input queue events on the activity thread. Callback failures
are logged and finish the activity. No game state is persisted across recreation.
See the [APK smoke check](NativeBuild.md#android-development-apk).

## iOS window scenes

The native iOS app uses the same player session or low-level probe
contract as Android. Launch supplies `UIApplicationMain`, a single-window
[UIKit scene delegate](https://developer.apple.com/documentation/uikit/uiscenedelegate)
and a root view controller. The controller owns the platform and graphics state.
`IOSPlatform` borrows the UIView and reports its current bounds in pixels using
the display scale. MetalRhi attaches its own CAMetalLayer below the view's
backing layer and removes it during swapchain shutdown.

Activation and layout changes redraw on the main thread when the view has a
nonzero drawable extent. A single [CADisplayLink](https://developer.apple.com/documentation/quartzcore/cadisplaylink)
drives subsequent frames. Resigning active or losing drawable extent invalidates
the link. Backgrounding releases the renderer, swapchain and device.
Reactivation rebuilds them on demand. Scene disconnection also detaches the view. C++ render failures are
logged and disconnect graphics without unwinding through UIKit.
The controller scales view-local UIKit touch points by the view's display
scale. The [development app](NativeBuild.md#ios-development-app) shares
Android's frame and touch contract. It has no persistent game state.

## Logging and the editor Console

Use the Core header `Log.h` in native game or engine code. Each call borrows
UTF-16 views and the host copies the text before returning. The optional
second argument is a category and defaults to `Game`.

```cpp
#include "Log.h"
#include "String_.h"

void ReportLoad(int count)
{
    libe::Log::Info(libe::String::Format(u"Loaded {} objects", count));
    libe::Log::Warning(u"Using default settings", u"Config");
    libe::Log::Error(u"Save could not be opened", u"Storage");
}
```

C# scripts use the same process history, file and category default. Calls
are available from managed startup through binding session disposal, including
on worker threads. Supply non-null strings.

```csharp
libe.Log.Info($"Loaded {count} objects");
libe.Log.Warning("Using default settings", "Config");
libe.Log.Error("Save could not be opened", "Storage");
```

Rebuild the native host and managed assemblies together for [binding ABI 12](Bindings.md#managed-logging).

Calls from worker threads and Windows reloadable game DLLs use the same
process history. Launch starts a UTF-8 file for each process and includes
any retained early messages. Desktop applications open it under `Logs/` next
to the executable before managed startup. Android uses `files/Logs/` in the
app's private storage with the `libmain.so` prefix. iOS uses `Library/Logs/`
in the app data container with the bundle executable name. Mobile lifecycle
events and callback failures also reach this file. Activity or scene recreation
within the same process keeps the file open.

When the log directory cannot be opened, Launch tries
`libe/Logs/` in the system temporary directory. File names include the
executable name (without the Windows .exe extension), UTC date and time,
and a random suffix. Each line includes
UTC time with milliseconds, level, category and message. Backslashes are
doubled. C0 controls and lone surrogates use `\uXXXX` escapes. File failures
report to stderr and leave in-memory logging available. Calls serialize
and flush synchronously, so avoid high-frequency logging in frame loops.

After opening a new file, the engine removes session logs last modified more
than 30 days ago from the same directory. Only regular files matching the
same product name and exact timestamp and suffix format are eligible.
It skips symlinks, the current file, and files held open by other engine
sessions. Unix writers use advisory locks. Older Unix builds did not hold
these locks, and their shortened names for dotted products are left alone.
Cleanup is best effort and runs once per launch.

Set `LIBE_LOG_RETENTION_DAYS` in the process environment before startup.
Values from 1 to 36500 set the age in days. Set it to 0 to disable deletion.
Invalid values also disable cleanup. The variable affects file retention only.

Open **Window > Console** in the editor. By default the tab shares the
Project dock. It can be moved, detached and restored with the layout.
The list follows new entries until you scroll up. Scroll to the bottom to
resume. Select a row to inspect its time and wrapped text, scroll within
the details to read more, and select the row again to close the details.
The detail preview shows up to 8,192 UTF-16 units per field.
The three level buttons show counts and toggle visibility. Collapse
groups consecutive visible entries with identical level, category and
message. Clear hides the current history in this window. The process
retains the latest 2,000 entries and the file keeps all messages written
during the run, including repeats and filtered entries.

Launch status and failures, scene EndPlay errors, PIE transitions and failures,
asset refresh issues and editor scene status use this path. Other writes to
stdout, stderr and managed Console are independent. Standalone players and
dedicated servers write files without creating a Console window. PIE shares
the editor process and its log.

## Dedicated server

[Server targets](BuildTool.md#build-a-dedicated-server) use the console entry
point and the normal Launch exception boundary. Each process runs one active
simulation scene. The engine creates its default scene without a platform
window, device, renderer, render thread, input router or game viewport.
Camera and reflected widget types remain available for shared scene and script
definitions. The Rhi module supplies headers only. GameViewport queries on
actors and components return null.

Launch runs managed startup when configured, loads the first scene from Build
Settings, then calls the native application descriptor's Configure hook. The
hook can populate the default scene if the scene list is empty. BeginPlay runs
before timing starts. Set the positive `ApplicationDesc::ServerTickRate` in
`GetApplicationDesc()` to cap ticks per second (default 30). Launch calls
`PlatformProcess::SleepUntil(previousTickStart + interval)` and passes actual
elapsed monotonic seconds to the simulation. A missed deadline returns
immediately. Each new deadline starts from the actual tick start, so scheduling
delays and slow ticks can reduce the rate without causing catch-up ticks.
Physics keeps its own stepping policy.

`SleepUntil` takes a `std::chrono::steady_clock::time_point`. On Windows each
calling thread reuses a high-resolution one-shot timer until thread exit.
The wait blocks without spinning or changing the system timer resolution.
If timer creation, arming or waiting fails, the thread uses
`std::this_thread::sleep_until` for the same deadline. Linux and macOS use
the standard wait directly.

Call `Engine::RequestExit()` on the owner thread or send SIGINT or SIGTERM
to the running server. Launch checks for shutdown between ticks, runs EndPlay
and closes the managed session before engine destruction. The server target
supplies the simulation host. Networking, session allocation and persistence
are separate concerns.

## Build products and IDE layout

`Targets/EditorEngine.Target.json` selects `libe.EditorEngine` as a WindowedExecutable. Windows links that entry as a GUI executable; Linux links a normal ELF executable. Engine remains a reusable library and needs no separate executable target. Core's original static-library target remains available.

The Windows solution contains Core, Platform, WindowsPlatform, Rhi, D3d12Rhi, Engine, and Launch under Engine/Runtime; EditorEngine under Engine/Editor; and authored C# tools/tests under Tools. LinuxPlatform and VulkanRhi replace WindowsPlatform and D3d12Rhi in the Linux target graph. Generating Linux does not rewrite the Windows solution. Each backend links only its own system libraries. Static archives are a bootstrap representation, not a final engine binary layout.

## Reproduce from Windows/WSL

```powershell
./Scripts/BuildEditor.ps1 -Platform Windows -Configuration Debug -SmokeTest
./Scripts/BuildEditor.ps1 -Platform Linux -Configuration Debug -SmokeTest
./Scripts/BuildEditor.ps1 -Platform Windows -Configuration Release -SmokeTest
./Scripts/BuildEditor.ps1 -Platform Linux -Configuration Release -SmokeTest
```

Use `-Run` instead to keep the editor open until you close it. The script bootstraps .NET 11 BuildTool on Windows. BuildTool directly invokes MSVC on Windows; the script publishes a self-contained Linux BuildTool and runs it inside the default WSL distribution to invoke Clang/GCC directly. PowerShell and WSL receive argument arrays, so repository paths with spaces do not require shell command construction. Set the intended default distribution before using the Linux script path.

After publishing the Linux BuildTool with the script, build directly from a Linux terminal at the repository root (for example `/mnt/c/Workspace/libeEngine`):

```sh
./Artifacts/Bin/Tools/BuildTool/Linux/x64/Debug/BuildTool build --project . --target EditorEngine --platform Linux --configuration Debug --compiler clang
./Artifacts/Bin/EditorEngine/Linux/x64/Debug/libe.EditorEngine/libe.EditorEngine
```

A native Linux .NET 11 SDK can also bootstrap BuildTool and generate with `--platform Linux`; generation is not tied to Windows. Keep host tool invocations and native target selection separate. BuildTool reevaluates module rules and directly executes the selected configuration. Native builds do not consume generated CMake/IDE definitions. See [direct native execution](NativeBuild.md).

## Build and run on macOS

An Apple-silicon Mac needs .NET 11, selected Xcode command-line tools, the optional
Metal Toolchain component, and DXC and SPIRV-Cross for the HLSL shaders.
See [Metal shader tool discovery](Graphics.md#metal-libraries). From the engine root:

```sh
dotnet run --project Source/Tools/BuildTool/BuildTool.csproj -- generate --project . --target EditorEngine --platform MacOS --architecture arm64
dotnet run --project Source/Tools/BuildTool/BuildTool.csproj -- build --project . --target EditorEngine --platform MacOS --architecture arm64 --configuration Debug
./Artifacts/Bin/EditorEngine/MacOS/arm64/Debug/libe.EditorEngine/libe.EditorEngine
```

The same commands accept Release. BuildTool embeds metallib bytes, so running from
another working directory requires no shader files.
macOS generation emits a build plan without replacing the Windows editing solution.
BuildEditor.ps1 and the external EditorSmokeTest executable remain Windows/WSL tools.

For editor rendering and workspace input, run the windowless regression on macOS
as on Windows and Linux. For Cocoa event delivery and Metal presentation changes,
select the relevant native-window test from a graphical session. For example, for Metal presentation:

```sh
LIBE_MACOS_GUI_TEST=1 dotnet test Source/Tools/BuildTool.Tests/BuildTool.Tests.csproj --filter FullyQualifiedName~MetalSwapchainClearsResizesAndRestores
```

The Cocoa probe checks native key and text delivery, resize and close. The Metal
probe checks swapchain submission, resize and minimize/restore. See
[Metal presentation](Graphics.md#metal-presentation) for opt-in compositor pixel diagnostics.

## Validation

Run `OffscreenEditorTests` for routine workspace regressions on Windows, Linux
or macOS. The test drives tab reordering, both splitter handles, camera controls,
Scene View and Game View, actor editing and Outliner actions through the
production editor.
See [windowless editor regression](Graphics.md#windowless-editor-regression).

Use `EditorSmokeTest` explicitly when validating native window integration on
Windows or WSL. The tool locates the visible editor by process ID and exercises
native tab drags, floating-window previews, redocking, resize,
suspend and restore. If a game manifest is supplied, the tool copies it into
an isolated test project, checks native text entry, and restarts the editor to
verify that tab placement, splitter ratios and floating window geometry persist.
The Windows test also exercises the IME message path. The tool saves a PNG when
a pixel probe times out.

The script publishes the Linux smoke tool self-contained under `Artifacts/Bin/Tools/EditorSmokeTest/Linux/x64/<Configuration>/`, so an older WSL .NET installation does not prevent GUI validation. It does not install a system-wide runtime. A visible Windows desktop or working DISPLAY/WSLg session is required; a headless invocation must not be reported as a passing GUI test.

For window placement alone, run `EditorSmokeTest <editor> <artifacts-directory> <game-manifest> --placement`.
This uses an isolated copy of the manifest and reopens the editor to check the normal size and position,
maximization on supported window managers, and recovery from a disconnected display. On Windows it
also tries a second display when one is available.

BuildTool's C# tests evaluate the real Launch rules in Runtime products for Windows GUI/console and Linux targets, preserve the Core static-library target, reject invalid whole-archive requests, and cover executable linking through transitive/diamond dependencies, header-only handling, platform-specific graph/source selection, portable diagnostic paths, configuration isolation, and stable generation. They do not substitute for native builds and GUI smoke tests. A WSLg pass validates this Linux/X11 path, not every Linux desktop or GPU driver.

References: [WSL GUI support](https://learn.microsoft.com/en-us/windows/wsl/tutorials/gui-apps), [Xlib reference](https://www.x.org/releases/current/doc/libX11/libX11/libX11.html).

## Managed startup

EditorEngine declares `scriptEntryPoint: libe.EditorStartup` in its Target. Launch hosts installed .NET 11 through nethost/hostfxr, enters the generated C# entrypoint and starts the native engine loop only after C# startup completes. The startup creates a detached Actor through its generated constructor and emits `Managed startup: created libe.Actor.`. This log should appear in editor smoke-test diagnostics before successful close.

BuildTool stages nethost beside the executable and writes runtimeconfig/deps and Script assemblies under the sibling Managed directory. Start the native editor executable; do not run the Script DLL with dotnet. Runtime files resolve relative to that executable rather than the current directory. The binding session drains on the owner thread before Engine shuts down native resources. An installed .NET 11 runtime is required; CLR unloading, hot reload, scene insertion and general managed gameplay callbacks remain future work. See Bindings.md.
