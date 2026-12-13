# libeEngine

A C++23 engine project using CPP.REF as a reference.

## Build and Run the Editor

The bootstrap opens one resizable editor window and draws a camera-projected RGB triangle through a real swapchain. Windows uses Win32 and Direct3D 12; Linux uses X11 (including WSLg) and Vulkan. Client widths of 1000 pixels or more use a blue background, and smaller widths use cyan, making resize-driven redraws visible. General scene rendering and editor widgets are not implemented yet.

From Windows PowerShell at the repository root:

```powershell
./Scripts/BuildEditor.ps1 -Platform Windows -Run
./Scripts/BuildEditor.ps1 -Platform Linux -Run
```

Use `-Configuration Release` to build Release. Use `-SmokeTest` instead of `-Run` to check visible triangle and swapchain pixels, repeated resize/redraw, minimize or unmap/restore, idle waiting, and close/exit automatically. PNG captures are saved under `Artifacts/Tests/EditorSmokeTest/<Platform>/<Configuration>/`. Without either switch, the script only generates and builds.

Requirements:

- Host: .NET 11 SDK for bootstrapping C# tools. Shader builds also require host DXC (with SPIR-V support on Linux); install DXC or set `LIBE_DXC` to its executable.
- Windows: Visual Studio with MSVC v145, Windows SDK, and .NET 11 support. BuildTool discovers Visual Studio through vswhere and directly invokes cl.exe, lib.exe, and link.exe. Visual Studio 2026 Insiders was used for validation.
- Linux through WSL: a default WSL 2 Linux distribution with WSLg, a C++23 Clang or GCC compiler, ar, X11 and Vulkan development headers/libraries, and a Vulkan 1.1+ driver (hardware or software). Ubuntu 24.04, Clang 20, and libX11 were used for validation. The script defaults to `clang++`; override with `-LinuxCompiler g++` if appropriate. On Ubuntu, the dependency packages include `clang`, `binutils`, `libx11-dev`, `libvulkan-dev`, and a driver such as `mesa-vulkan-drivers`; confirm the chosen compiler supports C++23.

The Windows host publishes BuildTool self-contained for Linux; that tool runs inside WSL and directly compiles and links an actual Linux ELF executable. Linux does not need the .NET SDK for this workflow. BuildTool and the smoke-test tool are published self-contained for Linux beneath Artifacts; the first publish may download runtime packages. No machine-wide Linux .NET installation is required.

Launch owns the platform entry points and common engine loop. EditorEngine supplies its window configuration through the Launch contract; runtime products can supply the same contract without depending on Editor modules.

See [platform architecture and manual commands](Docs/PlatformBootstrap.md) and [RHI, shader build and pixel validation](Docs/Graphics.md) for the current contracts and limits.

## Cross-platform native game

[SharedScene](Docs/NativeBuild.md#shared-native-game) runs the same C++ scene, camera, lighting and animated meshes on desktop, Android and iOS. Tap or click the crystal to toggle animation.

## iOS native build

On an Apple silicon Mac with Xcode, run `bash Scripts/RunMobileSmokeIOS.sh` to build [MobileSmoke](Docs/NativeBuild.md#ios-arm64) and execute it in a temporary iPhone simulator. Use `--platform iOS` to build against the device SDK.

With DXC, SPIRV-Cross and the Xcode Metal toolchain available, run `bash Scripts/RunMobileSmokeIOS.sh --app` to launch [MobileSmokeApp](Docs/NativeBuild.md#ios-development-app) and capture its rotating cube in the simulator.

## Android native build

Build the [MobileSmoke sample](Docs/NativeBuild.md#android-arm64) with the Android NDK to check arm64 compilation, static libraries and executable linking. Run it from an Android shell or [package MobileSmokeApp as a development APK](Docs/NativeBuild.md#android-development-apk) with DXC to test the same rotating cube on Vulkan, touch input, device rotation and background transitions.

## Project Generation

After cloning, install the .NET 11 SDK and run the following from PowerShell. No solution or previously built tools are required; the script restores NuGet packages and builds BuildTool from its tracked `.csproj` before generating the Windows editor solution. The first run needs access to the configured NuGet feeds (or cached packages). Visual Studio, the native compiler and DXC are not required for generation alone.

Generate the editing projects independently of a native build:

```powershell
./Scripts/GenerateProjects.ps1
```

The script resolves the repository from its own location, so it can also be invoked by its full path from another working directory. Use `-Target Core` to select the bootstrap library target; the default is `EditorEngine`. Run it again whenever editing projects need regeneration.

`libeEngine.slnx` remains in the repository root. Native IDE projects are generated under `Artifacts/Projects/EditorEngine/`. The solution groups modules under `Engine/Runtime` and `Engine/Editor`, with C# tools and tests under `Tools`. Select EditorEngine as the Visual Studio startup project to debug it.

Inspect the evaluated Linux build plan with the same module rules:

```powershell
./Scripts/GenerateProjects.ps1 -Platform Linux
```

Linux generation preserves the Windows solution. The existing `Core` static-library target is also available. Generated solutions, native projects, diagnostic plans, bindings, and build outputs are ignored by Git. Authored C# tool/test `.csproj` files remain tracked.

BuildTool discovers `Source/**/*.Module.cs`, `Targets/**/*.Target.json`, and `Source/Tools/**/*.csproj`. `libeEngine.libeproj` stores project identity and ownership, rather than file registration lists. Rules compile directly with Roslyn into isolated collectible contexts; source reading/parsing is asynchronous and bounded, and compilation supports cancellation. See [BuildTool definitions and generation](Docs/BuildTool.md).

Build natively without generating IDE files (run the Linux command inside Linux/WSL):

```sh
dotnet run --project Source/Tools/BuildTool/BuildTool.csproj -- build --project . --target EditorEngine --configuration Debug
# Other operations: rebuild, clean. Options: --jobs 8, --module libe.Core; Linux: --compiler clang|gcc.
```

Visual Studio native Build/Rebuild/Clean delegate to BuildTool. The default solution build requests the target once. Clean/rebuild remove the selected target/configuration outputs, including when invoked from a module project. See [direct build execution](Docs/NativeBuild.md) for the installation model, incremental behavior, and limits.

## Repository Layout

| Path | Purpose |
| --- | --- |
| `Source/Runtime/Core/` | Common foundation and the native managed-object root |
| `Source/Runtime/Numerics/` | Portable vector, quaternion, matrix and transform values |
| `Source/Runtime/Platform/` | OS-neutral platform contracts |
| `Source/Runtime/WindowsPlatform/`, `Source/Runtime/LinuxPlatform/` | Selected OS implementation |
| `Source/Runtime/Rhi/` | Graphics API-neutral device lifetime and adapter information |
| `Source/Runtime/D3d12Rhi/`, `Source/Runtime/VulkanRhi/` | Selected graphics device implementation |
| `Source/Runtime/Engine/` | Runtime initialization, tick, and shutdown |
| `Source/Runtime/Launch/` | Shared native entry points, startup/engine loop, and exception boundary |
| `Source/Editor/EditorEngine/` | Editor product configuration |
| `Source/Tools/` | C# and C++ development tools, and C# tool test projects |
| `Build/` | Authored build definitions and configuration |
| `Scripts/` | User-facing bootstrap, build, run, and validation scripts |
| `Targets/` | Authored product definitions |
| `ThirdParty/` | Dependency definitions, patches, licenses, and vendored source, when needed |
| `Artifacts/` | Generated code/projects, intermediates, binaries, and packages |

Native outputs use `Artifacts/Bin/<Target>/<Platform>/x64/<Configuration>/<ModuleId>/`. Managed tools use `Artifacts/Bin/Tools/` and `Artifacts/Obj/Tools/`. Rule assemblies are emitted and loaded in memory. Bindings will be generated under `Artifacts/Generated/Bindings/`; they are not tracked. Module boundaries do not dictate the eventual DLL layout.

## Runtime Baseline

Project-owned native code selects C++23 explicitly. Desktop builds target Windows/Linux x64 and macOS arm64. Android, iOS and iOS Simulator support arm64 native games and the low-level smoke project. BuildTool selects `/std:c++23` on MSVC 14.52+ and the fixed C++23 preview mode on older MSVC installations. Compiler mode alone does not guarantee standard-library feature availability across platforms.

Include the native managed-object root with `<Object.h>`. `libe::Object` has a protected constructor, virtual noexcept destructor, and deleted copy/move operations, with no generated header. HeaderTool currently generates offline type metadata from `LCLASS`/`LGBODY` markers; runtime type lookup, binding factories, native/C# reference tracking, and GC integration are not implemented. Platform RAII resources are independent of that managed-object model.

## Verification

C# xUnit tests run without a generated solution:

```powershell
dotnet test Source/Tools/BuildTool.Tests/BuildTool.Tests.csproj
dotnet test Source/Tools/HeaderTool.Tests/HeaderTool.Tests.csproj
```

Direct native integration tests require the host C++ toolchain. The project is also included in Visual Studio Test Explorer. Fixtures and test results stay under Artifacts. GUI smoke tests require an interactive Windows desktop or an available Linux X11/WSLg display and are run explicitly through `Scripts/BuildEditor.ps1 -SmokeTest`.

Actor and spatial-value contracts are in [Docs/Actor.md](Docs/Actor.md).
Scene ownership, ActorHandle and mutation-safe iteration are described in
[Docs/Scene.md](Docs/Scene.md). Actor-owned Components, component handles and
CameraComponent are described in [Docs/Components.md](Docs/Components.md).
Scene-independent Camera and RenderView snapshots are described in
[Docs/Camera.md](Docs/Camera.md).
The HeaderTool metadata format and current parser limits are documented in
[Docs/Reflection.md](Docs/Reflection.md).
For a reproducible Windows Release CPU comparison against SDK DirectXMath, run
`./Scripts/BenchmarkNumerics.ps1 -Samples 11`. Add `-Specializations` for packed
3D-math comparisons, or `-Extended` for inverse/determinant and other APIs.
Methodology, current results and memory-layout decisions are maintained together
in [Docs/NumericsOptimization.md](Docs/NumericsOptimization.md). Benchmark source,
scripts and the summary report are tracked; per-run CSVs and assembly dumps stay
under ignored `Artifacts/Benchmarks/Numerics/`.

BuildTool directly schedules native compilation, archiving, and linking, with compiler-reported header dependencies and content-based incremental builds. Shared libraries, packaging, bindings, and external engine/game composition remain future work. Repository conventions are in [AGENTS.md](AGENTS.md).
