# Platform and editor bootstrap

## Module boundaries

```text
EditorEngine (or a runtime product)
    -> Launch -> Engine -> selected WindowsPlatform, LinuxPlatform or MacOSPlatform
          |         |                     |
          +---------+------> Platform <---+
                                 |
                                Core
```

`Platform` is a header-only Runtime module containing the common `WindowDesc`, `PlatformApplication`, and `PlatformProcess` contracts. It has no OS headers or dependency on a concrete backend. Each backend publicly depends on Platform and supplies the same platform API symbols. Engine publicly depends on Platform and privately selects exactly one backend from `BuildContext.Platform`. Launch privately depends on Engine and publicly exposes the Platform contract. EditorEngine only depends on Launch. Runtime modules never depend on Editor modules.

`MacOSPlatform` supplies the same contracts using Cocoa and can be linked independently. Its borrowed Cocoa surface handle is the content NSView, and its extent and mouse coordinates use backing pixels. The backend handles window, keyboard, committed text, mouse, focus, resize and close events; marked IME composition is not exposed by the current event contract. Engine selects MacOSPlatform and RenderCore selects MetalRhi on macOS arm64. The editor uses the same Script workspace and renders the scene triangle and FPS inside its resizable viewport. The native executable is not yet packaged as an app bundle.

On a Mac with a logged-in graphical session, opt into the Cocoa platform smoke test with `LIBE_MACOS_GUI_TEST=1 dotnet test Source/Tools/BuildTool.Tests/BuildTool.Tests.csproj --filter FullyQualifiedName~MacOSPlatformOpensWindowAndProcessesEvents`. The test opens a real window, injects a key, observes committed text and resize, waits for a native close request and checks process exit. Without macOS or the opt-in it reports Skipped. It is not a graphics or Metal test. Platform event enqueueing wakes a blocked Cocoa wait when native callbacks produce events, including timer-driven close requests; test callers do not inject an extra wake event.

This uses static link-time implementation selection, rather than a virtual interface, runtime platform switch, plugin registry, or factory. `PlatformApplication` owns one opaque state allocation per open window; calls are ordinary nonvirtual function calls. OS state stays in the backend source files. Do not claim every abstraction has literally zero overhead: inline small pure helpers where useful, and measure hot paths before introducing more elaborate dispatch. The window/message APIs already cross an OS boundary.

Wrap reusable platform operations when the OS differences matter. `PlatformProcess::GetExecutablePath()` resolves the actual running executable rather than relying on the current directory; Windows uses the module filename, and Linux uses `/proc/self/exe`. `WriteError()` writes to stderr, and additionally to the Windows debugger. Keep standard portable facilities such as chrono and smart pointers directly available; do not introduce speculative Platform wrappers for every standard-library type.

Platform resources use ordinary C++ RAII. They do not inherit Object or pretend that reflection, bindings, or managed ownership already exist. Do not leak Win32 or X11 types into common headers.

## Application lifecycle

The current application owns one resizable top-level window and is confined to the main thread. `OpenWindow()` creates it, `PollEvents()` drains pending OS events, `WaitForEvents()` waits without spinning, and `CloseWindow()` releases it. Calling Poll/Wait without an open window returns false. Opening a second window on the same application is rejected. Destruction and explicit close both release the native window and display connection. Initialization failures unwind through RAII.

Windows registers a window class and uses a Win32 message procedure. A close request ends the engine loop, after which shutdown destroys the window. Linux opens an X11 connection and uses WM_PROTOCOLS/WM_DELETE_WINDOW for a normal window-manager close. It publishes the UTF-8 title and process ID, and waits on the X connection when idle. No display produces an explanatory error and exit code 1.

Engine opens the window, then initializes the selected RHI device, graphics queue and swapchain using a borrowed WindowSurface. It closes the window if graphics initialization fails, and destroys the swapchain before the device and window. See [RHI initialization](Graphics.md). Engine keeps Initialize, Tick, and Shutdown separate. Tick draws a transformed RGB triangle over black and a right-anchored FPS TextBlock continuously while visible, without an engine frame-rate cap. Windows uses DXGI sync interval zero; Vulkan prefers supported IMMEDIATE, then MAILBOX, then FIFO; macOS disables Metal layer display synchronization. At zero drawable extent it waits for window events and resets simulation/FPS timing on resume; this is not a general frame scheduler. OS-driven/mobile lifecycles can later call separate engine stages without inheriting a Windows-owned main loop. A native Wayland implementation is not present; WSLg displays the X11 backend through its X server integration.

Launch owns the native entry points, common startup/engine loop, and exception-to-exit-code boundary. Windows GUI targets select `Launch/Entry/Windows/Main.cpp` (wWinMain); Windows console targets, Linux and macOS select `Launch/Entry/Console/Main.cpp` (main). Its rules use both `BuildContext.Platform` and `BuildContext.OutputKind`, rather than checking a product name.

Launch forwards UTF-8 application arguments to managed startup through `ScriptApplication.Arguments`. Editor startup accepts `--project <game manifest>`, opens the manifest and stores its identity and directory before installing the workspace. An editor launched without a project still opens the bootstrap workspace.

`Launch.h` declares `GetApplicationDesc()`. Exactly one product module implements it. The descriptor provides the window definition and an optional Configure callback that runs after Engine initializes. EditorEngine uses that callback to mount the workspace submitted by its C# startup. Launch invokes the product through the shared contract and has no dependency on the editor module.

The Target's `entryModule` remains the product module (`libe.EditorEngine`), preserving executable output ownership and Target-file IDE placement. Launch is a reusable Runtime dependency, not a separate editor target. Its `LinkWholeArchive` rule prevents the archive's native entry functions from being omitted; full inclusion is scoped to Launch, with standard CRT initialization intact. The window opens at 1280x720. It uses `libeEngine Editor` by default and `<Project Name> - Editor` after managed startup opens a game manifest. Managed startup supplies the title through `ScriptApplication.WindowTitle` before native window creation. Scene rendering, widgets, keyboard/mouse input abstraction, multiple windows, DPI policy, display reconnection, and mobile lifecycle integration are outside this bootstrap.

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

An Apple-silicon Mac needs .NET 11, selected Xcode command-line tools, and the optional
Metal Toolchain component. From the engine root:

```sh
dotnet run --project Source/Tools/BuildTool/BuildTool.csproj -- generate --project . --target EditorEngine --platform MacOS --architecture arm64
dotnet run --project Source/Tools/BuildTool/BuildTool.csproj -- build --project . --target EditorEngine --platform MacOS --architecture arm64 --configuration Debug
./Artifacts/Bin/EditorEngine/MacOS/arm64/Debug/libe.EditorEngine/libe.EditorEngine
```

The same commands accept Release. Shader compilation uses native MSL assets embedded
as metallib bytes; running from another working directory requires no shader files.
macOS generation emits a build plan without replacing the Windows editing solution.
BuildEditor.ps1 and the external EditorSmokeTest executable remain Windows/WSL tools.

For repeatable Debug/Release window validation on a logged-in macOS graphical session:

```sh
LIBE_MACOS_GUI_TEST=1 LIBE_MACOS_PIXEL_TEST=1 dotnet test Source/Tools/BuildTool.Tests/BuildTool.Tests.csproj --filter FullyQualifiedName~MacOSEditorTests --verbosity normal
```

The C# tests build an isolated fixture from production LaunchApplication, Engine,
renderer/backend sources, and EditorEngine's window configuration. Only the fixture's
main is replaced by a native UI-thread driver; production modules have no test hooks.
The driver captures actual window pixels, converts the embedded screenshot profile to
sRGB for comparisons, and exports unscaled client RGB bytes to the same C# WindowCapture
validator used on Windows/Linux. It checks scene transform/interpolation, black clear,
right-anchored numeric FPS text, resize, minimize/restore, native close and exit 0.
It runs with Metal API Validation and checks stdout/stderr. A second unchanged build must perform no native work.
Screen-capture authorization is required; capture failures fail the opted-in test.
Captures are saved beneath
`Artifacts/Bin/Tools/BuildTool.Tests/Debug/net11.0/MacOSEditorCaptures/<Configuration>/`.
This probe does not automate keyboard camera movement or measure idle CPU on macOS.

Follow-up validation on 2026-11-21 covered the current black-clear/triangle/FPS scene
on macOS arm64 with Metal API Validation: Debug/Release actual window pixels,
resize, minimize/restore and clean close passed. NativeTextBlockLayout also passed
in Debug/Release, and the FontFace regression test passed (five focused cases total).
The initial Debug probe exposed a test readiness race: its first screenshot could
precede the first half-second FPS sample and contain FPS: --. The native driver now
polls for a numeric suffix before advancing, with a 15-second overall readiness
limit, while the shared C# validator still checks the complete scene. No production
entry point, renderer, timer or FPS behavior was changed to accommodate the test.

On 2026-11-21, liberty-MacBookPro passed both editor configurations and actual window
pixel checks. The regular EditorEngine target was also built in Debug/Release and its
unmodified Debug executable was launched and captured separately. Windows D3D12 and
WSL Linux Vulkan Debug GUI regression probes passed, including camera movement and idle
wait. App-bundle packaging, signing, Intel Macs and iOS remain unverified/unimplemented.

## Validation

`EditorSmokeTest` is a small authored C# tool included in the solution. It starts the editor from a different working directory, locates a visible window by process ID, verifies actual swapchain pixel colors, resizes it three times, suspends/restores the window (Win32 minimize/restore or X11 unmap/remap), captures PNGs, checks that the suspended editor waits without occupying a CPU core, sends the native close protocol, and requires exit code 0. It kills only its own child if a check times out. Linux uses the x64 Xlib ABI; the tool is not a general GUI automation framework.

The script publishes the Linux smoke tool self-contained under `Artifacts/Bin/Tools/EditorSmokeTest/Linux/x64/<Configuration>/`, so an older WSL .NET installation does not prevent GUI validation. It does not install a system-wide runtime. A visible Windows desktop or working DISPLAY/WSLg session is required; a headless invocation must not be reported as a passing GUI test.

BuildTool's C# tests evaluate the real Launch rules in Runtime products for Windows GUI/console and Linux targets, preserve the Core static-library target, reject invalid whole-archive requests, and cover executable linking through transitive/diamond dependencies, header-only handling, platform-specific graph/source selection, portable diagnostic paths, configuration isolation, and stable generation. They do not substitute for native builds and GUI smoke tests. A WSLg pass validates this Linux/X11 path, not every Linux desktop or GPU driver.

References: [WSL GUI support](https://learn.microsoft.com/en-us/windows/wsl/tutorials/gui-apps), [Xlib reference](https://www.x.org/releases/current/doc/libX11/libX11/libX11.html).

## Managed startup

EditorEngine declares `scriptEntryPoint: libe.EditorStartup` in its Target. Launch hosts installed .NET 11 through nethost/hostfxr, enters the generated C# entrypoint and starts the native engine loop only after C# startup completes. The startup creates a detached Actor through its generated constructor and emits `Managed startup: created libe.Actor.`. This log should appear in editor smoke-test diagnostics before successful close.

BuildTool stages nethost beside the executable and writes runtimeconfig/deps and Script assemblies under the sibling Managed directory. Start the native editor executable; do not run the Script DLL with dotnet. Runtime files resolve relative to that executable rather than the current directory. The binding session drains on the owner thread before Engine shuts down native resources. An installed .NET 11 runtime is required; CLR unloading, hot reload, scene insertion and general managed gameplay callbacks remain future work. See Bindings.md.
