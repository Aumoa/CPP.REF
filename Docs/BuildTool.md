# BuildTool project generation

## Command

```powershell
dotnet run --project Source/Tools/BuildTool/BuildTool.csproj -- generate --project . --target Core
```

`--project` accepts a directory or `libe.project.json`. It is resolved relative to the command's working directory; paths inside the manifest are relative to the manifest, and rule directories are relative to the rule file. `--target` is required. Optional `--platform Windows` and `--architecture x64` select the only currently supported backend. Unsupported values fail explicitly. `--help` describes the command.

Generation does not require Visual Studio to be installed. Building the generated C++ projects requires MSVC v145 and a Windows SDK. The .NET 11 SDK compiles both BuildTool and its rule assembly; no NuGet packages are required by BuildTool.

## Manifest version 1

The engine's authored manifest is:

```json
{
  "schemaVersion": 1,
  "name": "libeEngine",
  "owner": "Engine",
  "modules": [
    { "rules": "Source/Runtime/Core/Core.Module.cs", "type": "LibeModules.Core" }
  ],
  "tools": ["Source/Tools/BuildTool/BuildTool.csproj"],
  "targets": [
    { "name": "Core", "outputKind": "StaticLibrary", "modules": ["libe.Core"] }
  ]
}
```

All fields are required. Unknown properties and unsupported schema versions are rejected. Names are portable identifiers with optional dotted segments. `owner` is `Engine` or `Game` and applies to modules registered by this project. A standalone Game manifest can generate Game folders, but linking it to an engine manifest is future work.

Each module registration identifies a `*.Module.cs` file and its public, concrete, parameterless `ModuleRules` type. The type name is solely an evaluator entry point; the returned `Id` defines module identity. Tool paths explicitly register existing authored `Source/Tools/**/*.csproj` files. Tool compile items and references remain in those projects.

A target selects entry modules and an output kind. Initially only `StaticLibrary` with exactly one entry module is supported. All dependencies of that entry module are included; unrelated registered modules are omitted from the solution. Platform, architecture, and configuration are request context, rather than target identity. Each generated solution contains one selected target with Debug and Release configurations.

## Why targets belong to the project

Module rules describe a reusable source/dependency unit. Targets describe products assembled from entry modules and their dependency closures. A target belongs to the owning engine or game project, independently of the modules it selects. Keeping targets in the root manifest makes the available products visible in one place and avoids assigning product composition to an individual reusable module.

The current `Core` target is a bootstrap product selecting `libe.Core`; the matching names do not establish a one-to-one module/target relationship. As more product types are implemented, multiple targets can reuse modules with different entry points and composition. The current single-entry StaticLibrary restriction is an implementation limit. External games will own their target definitions while referring to reusable engine modules once cross-project resolution exists.

Targets are declarative JSON initially because their current settings are simple data. Complex conditional target rules or a large manifest may justify separate target definition files later; product ownership can remain at project scope regardless of file location.

## Module API

```csharp
using BuildTool.Rules;

namespace LibeModules;

public sealed class Core : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.Core",
        Role = ModuleRole.Runtime,
        GenerateBindings = false,
    };
}
```

`BuildContext` carries the project directory, module directory, target name, platform, architecture, and configuration. Rule evaluation returns an immutable `ModuleDefinition`, containing immutable arrays. Rules describe data and must not compile, generate, or perform other side effects. They are trusted executable C# code, with the same privileges as BuildTool.

| Property | Default | Purpose |
| --- | --- | --- |
| `Id` | Required | Explicit qualified module identity |
| `Role` | Required | Runtime, Editor, or Tool |
| `SourceDirectories` | `["Private"]` | Recursively scan C++ sources: `.cpp`, `.cc`, `.cxx` |
| `PublicIncludeDirectories` | `["Include"]` | Module and consumer include directories |
| `PrivateIncludeDirectories` | `["Private"]` | Module-only include directories |
| `PublicDependencies` | `[]` | Dependencies whose public settings also reach consumers |
| `PrivateDependencies` | `[]` | Dependencies whose public settings reach this module only |
| `PublicDefinitions` | `[]` | Preprocessor definitions exported to consumers |
| `PrivateDefinitions` | `[]` | Preprocessor definitions for this module only |
| `GenerateBindings` | `false` | Explicitly rejected when true until binding generation exists |

Directory paths are module-relative and must remain inside the owning project. Missing directories contribute no files; header-only modules are not supported yet. `.h`, `.hpp`, and `.inl` files in source/include directories appear in the IDE. `Tests/` is not scanned by default. C++23 and common warning/runtime options are backend defaults, rather than duplicated Core settings. Definitions and directories can vary by configuration; selected module IDs and roles must stay stable across Debug and Release.

The evaluator validates all registered modules for unique IDs, unknown dependencies, cycles, and direct or transitive Runtime-to-Editor dependencies before writing IDE files. Public include paths and definitions propagate through public dependency chains; private settings do not escape their module. Every dependency gets a native project reference for build ordering. The model is finalized before generation and can later be reused by a native executor.

## Generated files

| Location | Contents |
| --- | --- |
| `<ProjectRoot>/<name>.sln` | Editing solution, ignored by Git |
| `Artifacts/Projects/<Target>/<ModuleId>/` | Native `.vcxproj` and `.filters` |
| `Artifacts/Obj/Rules/<host runtime>/` | Temporary rules `.csproj`, assembly, and intermediates |
| `Artifacts/Bin/<Target>/Windows/x64/<Configuration>/<ModuleId>/` | Temporary native static libraries |
| `Artifacts/Obj/<Target>/Windows/x64/<Configuration>/<ModuleId>/` | Native intermediates |

Native file items and project references are registered once without configuration conditions, as required by Visual Studio's C++ project system. Files from all supported configurations remain visible; source files outside the active configuration use `ExcludedFromBuild` metadata. The `.filters` file uses the same file list. The native project root displays `*.Module.cs` and `libe.project.json`, where targets are declared, without a filter folder. This is a virtual IDE placement; authored files retain their physical locations.

GUIDs depend on logical identities and project-relative tool paths, so moving the repository does not change them. Files and entries are ordered deterministically. Unchanged generated files are left untouched. Regeneration replaces the current root solution with the selected target; projects from previous targets may remain unused under Artifacts. The generator does not recursively clean output directories or remove user files.

Native projects currently build each selected module as a static library with MSBuild. Dependency libraries remain separate; they are not merged into the entry archive. This is a temporary bootstrap representation, not a commitment that modules map to final product binaries. BuildTool native build orchestration, executable/shared-library targets, product assembly, tool orchestration, bindings, cross-project engine/game resolution, and non-Windows backends are not implemented yet.

The implementation is kept in one tool project, separated into `Rules` (public API), `ProjectModel` (compilation, validation, evaluated data), and `Generation` (Visual Studio output). A separate library can be extracted when another tool needs this API.
