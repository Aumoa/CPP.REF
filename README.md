# libeEngine

A new C++ engine project using CPP.REF as a reference.

## Repository Layout

| Path | Purpose |
| --- | --- |
| `Source/Runtime/` | C++ runtime modules, currently Core |
| `Source/Tools/` | Development tools, including BuildTool and the future HeaderTool |
| `Source/Editor/` | Future editor source |
| `ThirdParty/` | External dependency definitions, patches, licenses, and vendored source |
| `Build/` | Authored build definitions, configuration, and bootstrap scripts |
| `Assets/` | Engine shaders and resources |
| `Samples/` | Games using the external-game project model |
| `Tests/` | Integration tests |
| `Docs/` | Architecture and workflow documentation |
| `Artifacts/` | Generated files and build outputs; excluded from Git |

Directories are introduced when needed. The current bootstrap contains the Core runtime module and BuildTool.

## BuildTool Bootstrap

Requires the .NET 11 SDK. Run from the repository root:

```powershell
dotnet build Source/Tools/BuildTool/BuildTool.csproj
dotnet run --project Source/Tools/BuildTool/BuildTool.csproj --no-build
```

BuildTool currently exits successfully without performing any work. Its future scope includes compiling C++ and other project components, generating bindings and Visual Studio projects, assembling builds, and producing outputs for multiple target platforms.

Tool binaries and intermediate files are placed under `Artifacts/Bin/Tools/` and `Artifacts/Obj/Tools/`. Tools have no dependency on generated bindings or solutions.

## Generated Projects and Bindings

Among project and solution files, only authored tool `.csproj` files under `Source/Tools/` are committed. Visual Studio solutions, native projects, and all bindings code are generated and excluded from Git. Any bindings project files are generated too.

BuildTool will generate the editing solution in the owning project root and native IDE projects under `Artifacts/Projects/` from authored build definitions. The root solution remains excluded from Git. BuildTool or HeaderTool will generate bindings under `Artifacts/Generated/Bindings/`. These generation features are not implemented yet. A local, untracked solution has been assembled at `libeEngine.sln` with Core under `Engine/Runtime` and BuildTool under `Tools`.

External games will use the same build model and keep generated files in their own `Artifacts/` directories. They will identify an engine version separately from machine-local engine paths. The project manifest is named `libe.project.json`; module rules use `*.Module.cs`, and targets are initially declared in the manifest. The schema and rule evaluator are not implemented yet.

Repository policies and C++ naming conventions are documented in `AGENTS.md`.

## Visual Studio Layout

Use `Engine/Runtime`, `Engine/Editor`, `Game/Runtime`, `Game/Editor`, and shared `Tools` solution folders. Empty categories are omitted; the current solution contains `Engine/Runtime/Core` and `Tools/BuildTool`. This virtual hierarchy does not change source locations.

Each C++ module will have a generated `.vcxproj`; actual builds will be owned by BuildTool. Until that execution exists, Core uses a temporary MSBuild static-library bootstrap with authored inputs in `Build/Bootstrap/Core.props`. Module boundaries do not dictate DLL boundaries. C# tools retain their authored `.csproj` files, and any bindings projects remain generated and untracked.

The local editing solution is disposable. Until BuildTool implements generation, the following recreates the tools-only solution on a fresh clone:

```powershell
dotnet new sln --name libeEngine --format sln
dotnet sln libeEngine.sln add Source/Tools/BuildTool/BuildTool.csproj --solution-folder Tools
```

Add Core manually as a native static-library project under `Artifacts/Projects/Core/`, importing `Build/Bootstrap/Core.props` after `Microsoft.Cpp.props`, using the v145 toolset and Debug/Release x64 configurations. Nest it under `Engine/Runtime` and set the solution platforms to x64, mapping BuildTool to Any CPU.

To build the mixed native/C# solution, use Visual Studio with C++ desktop tools, a Windows SDK, and .NET 11 support. Run in its Developer PowerShell:

```powershell
msbuild libeEngine.sln -restore -m -p:Configuration=Debug -p:Platform=x64
msbuild libeEngine.sln -restore -m -p:Configuration=Release -p:Platform=x64
```

The installed Visual Studio 2026 Insiders MSBuild was used to verify both projects. `dotnet build` remains suitable for BuildTool's `.csproj` directly; use Visual Studio MSBuild for the mixed solution.

## Core Runtime Bootstrap

The native baseline is C++23 for Windows, Android, macOS, Linux, and iOS. Only Windows x64 is configured and validated by the current local IDE project; the other platform builds will be introduced with BuildTool support. Check target toolchain support when adopting standard library features. The installed MSVC maps the explicit `stdcpp23` setting to `/std:c++23preview`.

Include the public root type with `<Object.h>`. `libe::Object` is the native base of all engine-managed classes and is deliberately hand-maintained without an `Object.generated.h` or generated body. It has a protected constructor, a virtual noexcept destructor, and no copy or move operations. It currently provides the root type only; reflection, factories, reference ownership, and C# GC integration are not implemented.

The manually assembled, ignored `Artifacts/Projects/Core/Core.vcxproj` imports tracked source and compiler settings from `Build/Bootstrap/Core.props`. The temporary output is `Artifacts/Bin/Bootstrap/Windows/x64/<Configuration>/Core/Core.lib`; intermediates use the matching `Artifacts/Obj/Bootstrap/` hierarchy. No bindings or module-rule evaluator are needed to build this bootstrap.
