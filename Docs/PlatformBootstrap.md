# Platform and editor bootstrap

## Module boundaries

```text
EditorEngine (or a runtime product)
    -> Launch -> Engine -> selected WindowsPlatform or LinuxPlatform
          |         |                     |
          +---------+------> Platform <---+
                                 |
                                Core
```

`Platform` is a header-only Runtime module containing the common `WindowDesc`, `PlatformApplication`, and `PlatformProcess` contracts. It has no OS headers or dependency on a concrete backend. Each backend publicly depends on Platform and supplies the same platform API symbols. Engine publicly depends on Platform and privately selects exactly one backend from `BuildContext.Platform`. Launch privately depends on Engine and publicly exposes the Platform contract. EditorEngine only depends on Launch. Runtime modules never depend on Editor modules.

This uses static link-time implementation selection, rather than a virtual interface, runtime platform switch, plugin registry, or factory. `PlatformApplication` owns one opaque state allocation per open window; calls are ordinary nonvirtual function calls. OS state stays in the backend source files. Do not claim every abstraction has literally zero overhead: inline small pure helpers where useful, and measure hot paths before introducing more elaborate dispatch. The window/message APIs already cross an OS boundary.

Wrap reusable platform operations when the OS differences matter. `PlatformProcess::GetExecutablePath()` resolves the actual running executable rather than relying on the current directory; Windows uses the module filename, and Linux uses `/proc/self/exe`. `WriteError()` writes to stderr, and additionally to the Windows debugger. Keep standard portable facilities such as chrono and smart pointers directly available; do not introduce speculative Platform wrappers for every standard-library type.

Platform resources use ordinary C++ RAII. They do not inherit Object or pretend that reflection, bindings, or managed ownership already exist. Do not leak Win32 or X11 types into common headers.

## Application lifecycle

The current application owns one resizable top-level window and is confined to the main thread. `OpenWindow()` creates it, `PollEvents()` drains pending OS events, `WaitForEvents()` waits without spinning, and `CloseWindow()` releases it. Calling Poll/Wait without an open window returns false. Opening a second window on the same application is rejected. Destruction and explicit close both release the native window and display connection. Initialization failures unwind through RAII.

Windows registers a window class and uses a Win32 message procedure. A close request ends the engine loop, after which shutdown destroys the window. Linux opens an X11 connection and uses WM_PROTOCOLS/WM_DELETE_WINDOW for a normal window-manager close. It publishes the UTF-8 title and process ID, and waits on the X connection when idle. No display produces an explanatory error and exit code 1.

Engine keeps Initialize, Tick, and Shutdown separate. Tick currently waits for events because there is no renderer or simulation; this is not a future frame scheduler. OS-driven/mobile lifecycles can later call separate engine stages without inheriting a Windows-owned main loop. A native Wayland implementation is not present; WSLg displays the X11 backend through its X server integration.

Launch owns the native entry points, common startup/engine loop, and exception-to-exit-code boundary. Windows GUI targets select `Launch/Entry/Windows/Main.cpp` (wWinMain); Windows console targets and Linux select `Launch/Entry/Console/Main.cpp` (main). Its rules use both `BuildContext.Platform` and `BuildContext.OutputKind`, rather than checking a product name.

`Launch.h` declares `GetApplicationWindowDesc()`. Exactly one product module implements it; EditorEngine's implementation only sets the editor window title. Launch calls the product through this shared contract using an ordinary linked function, with no virtual dispatch, runtime registry, or Launch-to-Editor module dependency. This is a product configuration hook, not a replacement for Engine's separate lifecycle stages. Another runtime product can depend on Launch and define the same function. Additional configuration/lifecycle hooks should be added when real product requirements arise.

The Target's `entryModule` remains the product module (`libe.EditorEngine`), preserving executable output ownership and Target-file IDE placement. Launch is a reusable Runtime dependency, not a separate editor target. Its `LinkWholeArchive` rule prevents the archive's native entry functions from being omitted; full inclusion is scoped to Launch, with standard CRT initialization intact. The window opens at 1280x720 with the title `libeEngine Editor`. Rendering, widgets, keyboard/mouse input abstraction, multiple windows, DPI policy, display reconnection, and mobile lifecycle integration are outside this bootstrap.

## Build products and IDE layout

`Targets/EditorEngine.Target.json` selects `libe.EditorEngine` as a WindowedExecutable. Windows links that entry as a GUI executable; Linux links a normal ELF executable. Engine remains a reusable library and needs no separate executable target. Core's original static-library target remains available.

The Windows solution contains Core, Platform, WindowsPlatform, Engine, and Launch under Engine/Runtime; EditorEngine under Engine/Editor; and authored C# tools/tests under Tools. LinuxPlatform replaces WindowsPlatform in the Linux target graph. Generating Linux does not rewrite the Windows solution. Each backend links only its own system libraries. Static archives are a bootstrap representation, not a final engine binary layout.

## Reproduce from Windows/WSL

```powershell
./Build/BuildEditor.ps1 -Platform Windows -Configuration Debug -SmokeTest
./Build/BuildEditor.ps1 -Platform Linux -Configuration Debug -SmokeTest
./Build/BuildEditor.ps1 -Platform Windows -Configuration Release -SmokeTest
./Build/BuildEditor.ps1 -Platform Linux -Configuration Release -SmokeTest
```

Use `-Run` instead to keep the editor open until you close it. The script runs the .NET 11 BuildTool on Windows, discovers Visual Studio MSBuild for Windows, and invokes CMake/Clang inside the default WSL distribution for Linux. PowerShell and WSL receive argument arrays, so repository paths with spaces do not require shell command construction. Set the intended default distribution before using the Linux script path.

After generating Linux projects, they can also be built directly from a Linux terminal at the repository root (for example `/mnt/c/Workspace/libeEngine`):

```sh
cmake -S Artifacts/Projects/EditorEngine/Linux/x64/Debug -B Artifacts/Obj/EditorEngine/Linux/x64/Debug/CMake -G 'Unix Makefiles' -DCMAKE_CXX_COMPILER=clang++
cmake --build Artifacts/Obj/EditorEngine/Linux/x64/Debug/CMake --parallel
./Artifacts/Bin/EditorEngine/Linux/x64/Debug/libe.EditorEngine/libe.EditorEngine
```

A native Linux .NET 11 SDK can also bootstrap BuildTool and generate with `--platform Linux`; generation is not tied to Windows. Keep host tool invocations and native target selection separate. Linux projects are generated per configuration; do not use a multi-configuration CMake generator or reuse another configuration's evaluated rules. CMake is generated under Artifacts, never an authored source list.

## Validation

`EditorSmokeTest` is a small authored C# tool included in the solution. It starts the editor from a different working directory, locates a visible window by process ID, verifies a nonzero client area, resizes it, checks that idle execution does not occupy a CPU core, sends the native close protocol, and requires exit code 0. It kills only its own child if a check times out. Linux uses the x64 Xlib ABI; the tool is not a general GUI automation framework.

The script publishes the Linux smoke tool self-contained under `Artifacts/Bin/Tools/EditorSmokeTest/Linux/x64/<Configuration>/`, so an older WSL .NET installation does not prevent GUI validation. It does not install a system-wide runtime. A visible Windows desktop or working DISPLAY/WSLg session is required; a headless invocation must not be reported as a passing GUI test.

BuildTool's C# tests evaluate the real Launch rules in Runtime products for Windows GUI/console and Linux targets, preserve the Core static-library target, reject invalid whole-archive requests, and cover executable linking through transitive/diamond dependencies, header-only handling, platform-specific graph/source selection, portable CMake paths, configuration isolation, and stable generation. They do not substitute for native builds and GUI smoke tests. A WSLg pass validates this Linux/X11 path, not every Linux desktop or GPU driver.

References: [WSL GUI support](https://learn.microsoft.com/en-us/windows/wsl/tutorials/gui-apps), [Xlib reference](https://www.x.org/releases/current/doc/libX11/libX11/libX11.html), and [CMake target links](https://cmake.org/cmake/help/latest/command/target_link_libraries.html).

On this WSL installation, GNU Make occasionally reports subsecond clock-skew warnings for files on the Windows-mounted drive. Native compilation and GUI checks completed successfully; a production build environment should keep host/guest clocks aligned and use a consistent filesystem for intermediates. This is an environment limitation, not a skipped build or GUI test.
