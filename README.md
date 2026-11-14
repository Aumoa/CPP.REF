# libeEngine

A C++23 engine project using CPP.REF as a reference.

## Generate and Build

Requires the .NET 11 SDK. Run from the repository root:

```powershell
dotnet run --project Source/Tools/BuildTool/BuildTool.csproj -- generate --project . --target Core
```

BuildTool compiles the registered C# module rules, evaluates Debug/Release settings, and generates:

- `libeEngine.sln` in the project root, with `Engine/Runtime/Core` and `Tools/BuildTool`.
- `Artifacts/Projects/Core/libe.Core/libe.Core.vcxproj` and its filters.

The solution and native projects are ignored by Git and can be regenerated. Tool `.csproj` files remain authored inputs. Repeating generation preserves unchanged IDE files and their timestamps.

To build the mixed native/C# solution, run in a Visual Studio Developer PowerShell with the v145 C++ tools, Windows SDK, and .NET 11 support:

```powershell
msbuild libeEngine.sln -restore -m -p:Configuration=Debug -p:Platform=x64
msbuild libeEngine.sln -restore -m -p:Configuration=Release -p:Platform=x64
```

Visual Studio 2026 Insiders MSBuild was used for validation. `dotnet build Source/Tools/BuildTool/BuildTool.csproj` can bootstrap the tool without a solution. Native projects currently build static libraries directly through MSBuild; BuildTool native execution and final product assembly are future work.

## Definitions and Layout

`libe.project.json` registers modules, authored tool projects, and targets. `Source/Runtime/Core/Core.Module.cs` defines `libe.Core`; the `Core` target selects it as its entry module. See [BuildTool definitions and generation](Docs/BuildTool.md) for the schema, rule API, and current limitations.

| Path | Purpose |
| --- | --- |
| `Source/Runtime/<Module>/Include/` | Public C++ headers, included relative to this directory |
| `Source/Runtime/<Module>/Private/` | C++ implementation and internal headers |
| `Source/Tools/` | Authored development tools |
| `Source/Editor/` | Future editor modules |
| `ThirdParty/` | External dependency definitions, patches, licenses, vendored source |
| `Build/` | Authored build configuration and scripts, when needed |
| `Assets/`, `Samples/`, `Tests/`, `Docs/` | Engine resources, independent sample games, integration tests, documentation |
| `Artifacts/` | Ignored generated files, intermediates, binaries, packages |

Directories are introduced as needed. Native outputs currently use `Artifacts/Bin/<Target>/Windows/x64/<Configuration>/<ModuleId>/`, with matching `Artifacts/Obj/` paths. Tools use `Artifacts/Bin/Tools/` and `Artifacts/Obj/Tools/`; rule compilation uses `Artifacts/Obj/Rules/<host runtime>/`.

Solution folders use `Engine/Runtime`, `Engine/Editor`, `Game/Runtime`, `Game/Editor`, and shared `Tools`; empty categories are omitted. Each C++ module has its own generated IDE project. Module boundaries do not dictate the eventual DLL layout.

Bindings and their project files will be generated under the owning project's `Artifacts/Generated/Bindings/` and remain untracked. External engine/game composition and other target platforms are not implemented yet. Repository policies and naming conventions are in [AGENTS.md](AGENTS.md).

## Core Runtime

The native baseline is C++23 for Windows, Android, macOS, Linux, and iOS. The current generator supports Windows x64 only. The installed MSVC maps `stdcpp23` to `/std:c++23preview`; check target toolchain support before adopting library features.

Include the public root type with `<Object.h>`. `libe::Object` is the native base of all engine-managed classes, maintained without `Object.generated.h`. It has a protected constructor, virtual noexcept destructor, and deleted copy/move operations. Reflection, factories, reference ownership, and C# GC integration are future work.

## Verification

The CLI integration tests require Python 3 and .NET 11:

```powershell
python Tests/BuildTool/test_generation.py
```
