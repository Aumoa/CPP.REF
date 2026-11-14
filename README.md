# libeEngine

A C++23 engine project using CPP.REF as a reference.

## Build and Run the Editor

The bootstrap opens one resizable, empty editor window. Windows uses Win32; Linux uses X11, including WSLg. Rendering and editor widgets are not implemented yet.

From Windows PowerShell at the repository root:

```powershell
./Build/BuildEditor.ps1 -Platform Windows -Run
./Build/BuildEditor.ps1 -Platform Linux -Run
```

Use `-Configuration Release` to build Release. Use `-SmokeTest` instead of `-Run` to check window creation, resize, idle waiting, and close/exit automatically. Without either switch, the script only generates and builds.

Requirements:

- Host: .NET 11 SDK for bootstrapping C# tools.
- Windows: Visual Studio with MSVC v145, Windows SDK, and .NET 11 support. The script discovers MSBuild through vswhere, with Developer PowerShell as a fallback. Visual Studio 2026 Insiders was used for validation.
- Linux through WSL: a default WSL 2 Linux distribution with WSLg, CMake 3.24+, Make, a C++23 compiler, and X11 development headers/libraries. Ubuntu 24.04, Clang 20, and libX11 were used for validation. The script defaults to `clang++`; override with `-LinuxCompiler g++` if appropriate. On Ubuntu, the dependency packages include `clang`, `cmake`, `make`, and `libx11-dev`; confirm the chosen compiler supports C++23.

The Windows host generates Linux build files, then WSL compiles and runs an actual Linux ELF executable. Linux does not need the .NET SDK for this workflow. The smoke-test tool is published self-contained for Linux beneath Artifacts; the first publish may download runtime packages. No machine-wide Linux .NET installation is required.

Launch owns the platform entry points and common engine loop. EditorEngine supplies its window configuration through the Launch contract; runtime products can supply the same contract without depending on Editor modules.

See [platform architecture and manual commands](Docs/PlatformBootstrap.md) for direct execution from Linux and the current limits.

## Project Generation

Generate the Windows editor solution independently of building it:

```powershell
dotnet run --project Source/Tools/BuildTool/BuildTool.csproj -- generate --project . --target EditorEngine
```

`libeEngine.sln` remains in the repository root. Native IDE projects are generated under `Artifacts/Projects/EditorEngine/`. The solution groups modules under `Engine/Runtime` and `Engine/Editor`, with C# tools and tests under `Tools`. Select EditorEngine as the Visual Studio startup project to debug it.

Generate Linux CMake files with the same evaluated module rules:

```powershell
dotnet run --project Source/Tools/BuildTool/BuildTool.csproj -- generate --project . --target EditorEngine --platform Linux
```

Linux generation preserves the Windows solution. The existing `Core` static-library target is also available. Generated solutions, native projects, CMake files, bindings, and build outputs are ignored by Git. Authored C# tool/test `.csproj` files remain tracked.

BuildTool discovers `Source/**/*.Module.cs`, `Targets/**/*.Target.json`, and `Source/Tools/**/*.csproj`. `libe.project.json` stores project identity and ownership, rather than file registration lists. Rules compile directly with Roslyn into isolated collectible contexts; source reading/parsing is asynchronous and bounded, and compilation supports cancellation. See [BuildTool definitions and generation](Docs/BuildTool.md).

## Repository Layout

| Path | Purpose |
| --- | --- |
| `Source/Runtime/Core/` | Common foundation and the native managed-object root |
| `Source/Runtime/Platform/` | OS-neutral platform contracts |
| `Source/Runtime/WindowsPlatform/`, `Source/Runtime/LinuxPlatform/` | Selected OS implementation |
| `Source/Runtime/Engine/` | Runtime initialization, tick, and shutdown |
| `Source/Runtime/Launch/` | Shared native entry points, startup/engine loop, and exception boundary |
| `Source/Editor/EditorEngine/` | Editor product configuration |
| `Source/Tools/` | Authored C# tools and test projects |
| `Build/` | Authored bootstrap scripts and build configuration |
| `Targets/` | Authored product definitions |
| `ThirdParty/` | Dependency definitions, patches, licenses, and vendored source, when needed |
| `Artifacts/` | Generated code/projects, intermediates, binaries, and packages |

Native outputs use `Artifacts/Bin/<Target>/<Platform>/x64/<Configuration>/<ModuleId>/`. Tools use `Artifacts/Bin/Tools/` and `Artifacts/Obj/Tools/`. Rule assemblies are emitted and loaded in memory. Bindings will be generated under `Artifacts/Generated/Bindings/`; they are not tracked. Module boundaries do not dictate the eventual DLL layout.

## Runtime Baseline

Project-owned native code selects C++23 explicitly. Windows/Linux x64 currently have bootstrap implementations; Android, macOS, and iOS remain future work. The installed MSVC maps `stdcpp23` to `/std:c++23preview`; compiler mode alone does not guarantee standard-library feature availability across platforms.

Include the native managed-object root with `<Object.h>`. `libe::Object` has a protected constructor, virtual noexcept destructor, and deleted copy/move operations, with no generated header. Reflection, factories, reference ownership, and C# GC integration are not implemented. Platform RAII resources are independent of that managed-object model.

## Verification

C# xUnit tests run without a generated solution:

```powershell
dotnet test Source/Tools/BuildTool.Tests/BuildTool.Tests.csproj
```

The project is also included in Visual Studio Test Explorer. Fixtures and test results stay under Artifacts. GUI smoke tests require an interactive Windows desktop or an available Linux X11/WSLg display and are run explicitly through `BuildEditor.ps1 -SmokeTest`.

BuildTool currently generates native build descriptions; MSBuild/CMake execute them. A direct native BuildTool executor, shared libraries, packaging, bindings, and external engine/game composition remain future work. Repository conventions are in [AGENTS.md](AGENTS.md).
