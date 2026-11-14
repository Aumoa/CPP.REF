# libeEngine

A new C++ engine project using CPP.REF as a reference.

## Repository Layout

| Path | Purpose |
| --- | --- |
| `Source/Runtime/` | C++ runtime modules |
| `Source/Tools/` | Development tools, including BuildTool and the future HeaderTool |
| `Source/Editor/` | Future editor source |
| `ThirdParty/` | External dependency definitions, patches, licenses, and vendored source |
| `Build/` | Authored build definitions, configuration, and bootstrap scripts |
| `Assets/` | Engine shaders and resources |
| `Samples/` | Games using the external-game project model |
| `Tests/` | Integration tests |
| `Docs/` | Architecture and workflow documentation |
| `Artifacts/` | Generated files and build outputs; excluded from Git |

Directories are introduced when needed. Only the tools bootstrap currently exists.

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

BuildTool will generate editing solutions and projects under `Artifacts/Projects/` from authored build definitions. BuildTool or HeaderTool will generate bindings under `Artifacts/Generated/Bindings/`. These generation features are not implemented yet; there is currently no solution to open. Open the BuildTool `.csproj` directly in a compatible Visual Studio version when needed.

External games will use the same build model and keep generated files in their own `Artifacts/` directories. They will identify an engine version separately from machine-local engine paths. The game definition format is not yet implemented.

Repository policies and C++ naming conventions are documented in `AGENTS.md`.
