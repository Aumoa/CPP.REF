# BuildTool project generation

## Command

```powershell
dotnet run --project Source/Tools/BuildTool/BuildTool.csproj -- generate --project . --target Core
```

`--project` accepts a directory or `libe.project.json`. It is resolved relative to the command's working directory; paths inside the manifest are relative to the manifest, and rule directories are relative to the rule file. `--target` is required. Optional `--platform Windows|Linux` (default Windows) and `--architecture x64` select the backend. Windows emits Visual Studio files; Linux emits per-configuration CMake files. Unsupported values fail explicitly. `--help` describes the command.

Generation does not require Visual Studio to be installed. Windows builds require MSVC v145 and a Windows SDK. Linux builds require CMake 3.24+, a C++23 compiler, and the system libraries requested by the selected modules. The .NET 11 SDK bootstraps BuildTool and restores its Microsoft.CodeAnalysis.CSharp dependency. The built tool compiles rules directly with Roslyn against its .NET 11 runtime; generation does not invoke an SDK compiler or require Visual Studio.

## Manifest version 3

The engine's authored manifest contains only project-level metadata:

```json
{
  "schemaVersion": 3,
  "name": "libeEngine",
  "owner": "Engine"
}
```

All fields are required; unknown properties and unsupported schema versions are rejected. `owner` is `Engine` or `Game`. The manifest is displayed once as a Solution Item under the owning Engine or Game solution folder. A standalone Game project is supported, but engine/game composition is future work. Future engine requirements and plugin/feature selection belong at project scope when those features are implemented.

Version 3 replaces version 2's `modules`, `targets`, and `tools` registration arrays with convention-based discovery. Remove those arrays when migrating; do not keep duplicate lists of definitions in the manifest.

## Definition discovery

| Item | Search location |
| --- | --- |
| C++ module rules | `Source/**/*.Module.cs` |
| Product targets | `Targets/**/*.Target.json` |
| Authored C# tools and test projects | `Source/Tools/**/*.csproj` |

Discovered files are sorted by ordinal path for deterministic processing. Search excludes directories named `Artifacts`, `bin`, `obj`, `.git`, or `.vs` (case-insensitively), reparse points, and subtrees containing another `libe.project.json`. Searches do not extend into ThirdParty, Samples, or arbitrary directories outside the owning project. At least one module and target must be found; projects with no C# tools are allowed.

For each `<RuleName>.Module.cs`, the compiled assembly must contain exactly one public, concrete, non-generic `ModuleRules` class named `<RuleName>` with a public parameterless constructor. Namespaces are allowed, but the simple rule class names must be unique within the project so file/type matching is unambiguous. The returned module `Id` is the logical identity, independent of the rule file and class name. Each concrete rule class must have its own matching file.

Discovery identifies available definitions, rather than selecting all discovered modules for compilation. The selected target's `entryModule` and module dependency graph continue to determine which native projects are generated. C# tools and tests retain source membership and references in their authored `.csproj` files and appear under Tools automatically. No load-phase metadata or plugin system is introduced by discovery.

## Rules compilation and lifetime

BuildTool follows CPP.REF's Roslyn-based compiler approach: create syntax trees, resolve metadata references, build a CSharpCompilation, then emit an assembly and portable PDB. It uses Microsoft.CodeAnalysis.CSharp 4.13 with the explicit C# 13 language baseline. Framework imports, .NET 11 framework symbols, nullable checking, and Release optimization preserve the previous rules project's supported defaults. The generated import source exists only in memory.

Source files are read asynchronously and parsed through Parallel.ForEachAsync, bounded by the host processor count. Syntax trees retain source order despite parallel work. The CPU-bound emit runs on the thread pool with Roslyn's concurrentBuild and deterministic options enabled. Compiler warnings and errors are sorted by source location and diagnostic ID; errors include the source file, line/column, and compiler code. Cancellation flows from Ctrl+C through reading, parsing, emit, and rule binding. Rule evaluation and IDE file generation remain sequential; this is not a fully asynchronous build executor.

Metadata references are cached immutable references to the host's trusted framework assemblies and the BuildTool API. Rules cannot implicitly reference arbitrary NuGet dependencies merely because they are loaded by the host. Compilation produces DLL/PDB byte images in memory, without a compiler subprocess, temporary rules project, output-directory contention, or persistent assembly cache.

Each result loads into a separate collectible AssemblyLoadContext that shares the host's ModuleRules and ModuleDefinition types. Evaluation returns only the immutable host model, after which the context is marked for unloading. Independent and repeated compilations can therefore coexist with the same assembly/type names. Unloading is cooperative and completes once reflection metadata and rule instances are no longer referenced; rules must still obey the no-side-effects contract.

A framework-dependent .NET 11 host and the packaged Roslyn assemblies are required at generation time. The .NET SDK is needed to build BuildTool, tools/tests, and other C# projects; it is not needed for the rules compiler itself. Old ignored Rules.csproj outputs from earlier versions are no longer used.

## Target files, version 1

Target definitions are discovered recursively under `Targets/`. For example, `Targets/Core.Target.json` contains:

```json
{
  "schemaVersion": 1,
  "name": "Core",
  "outputKind": "StaticLibrary",
  "entryModule": "libe.Core"
}
```

All fields are required. Target names must be unique within the project; unknown properties, unsupported versions/output kinds, and unknown entry modules are rejected. Target schema version 1 is unchanged by the move to manifest schema version 3.

Each target identifies a product through its name, output kind, and entry module. `outputKind` supports `StaticLibrary`, `Executable` (console), and `WindowedExecutable` (Windows GUI; a normal executable on Linux). For executable products, only the entry module becomes an executable; compiled dependencies remain separate static libraries, and header-only modules produce no binary. An executable entry must contain C++ sources. The entry module and its dependency closure are selected for generation; unrelated modules are omitted. Platform, architecture, and configuration remain request context. Each Windows solution still contains one selected target with Debug and Release configurations; discovering multiple targets does not enable simultaneous multi-target solution builds.

## Target ownership and IDE placement

Module rules describe a reusable source/dependency unit; targets describe products assembled from an entry module and its dependencies. Targets belong to the engine or game project and are discovered beneath its Targets directory, with separate definition files so each file can appear beside its product's entry module in the IDE.

- A native project displays its own `*.Module.cs` and every discovered target whose `entryModule` matches that module, directly at the project root with no filter folder.
- Dependency modules do not inherit their consumer's target file. Multiple targets sharing one entry module appear together in that entry module's project.
- Target files for modules outside the selected graph are omitted from the solution.
- `libe.project.json` appears once as a Solution Item in the existing `Engine` or `Game` solution folder, even when the entry module is a Tool. It is never copied into native module projects.

These are virtual IDE placements. Physical files remain in their authored source directories and `Targets/`; file locations do not dictate module ownership.

The current `Core` target is a bootstrap library target, not a requirement that every module has a matching target. Future editor/game products can select their own entry modules and reuse shared dependencies once the corresponding product types and cross-project resolution are implemented. Targets remain declarative JSON while their settings are simple data; C# target rules are not needed yet.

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

`BuildContext` carries the project directory, module directory, target name, platform, architecture, configuration, and the selected target output kind (`OutputKind`). Rule evaluation returns an immutable `ModuleDefinition`, containing immutable arrays. Rules describe data and must not compile, generate, or perform other side effects. They are trusted executable C# code, with the same privileges as BuildTool.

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
| `SystemLibraries` | `[]` | Platform system library names (e.g. `user32.lib`, `X11`); no paths or build expressions |
| `LinkWholeArchive` | `false` | Opt a compiled dependency archive into full inclusion when linking an executable; used by Launch for native entry points |
| `GenerateBindings` | `false` | Explicitly rejected when true until binding generation exists |

Directory paths are module-relative and must remain inside the owning project. Missing directories contribute no files. Modules with headers and no sources are header-only: Visual Studio represents them as Utility projects, and CMake uses INTERFACE libraries. They may export public dependencies and definitions, but cannot declare private dependencies, private definitions, system libraries, or whole-archive linking. Empty modules are rejected. Header-only status must remain stable across configurations. `.h`, `.hpp`, and `.inl` files in source/include directories appear in the IDE. `Tests/` is not scanned by default. C++23 and common warning/runtime options are backend defaults, rather than duplicated Core settings. Definitions and directories can vary by configuration; selected module IDs and roles must stay stable across Debug and Release.

The evaluator validates all discovered modules for unique IDs, unknown dependencies, cycles, and direct or transitive Runtime-to-Editor dependencies before writing IDE files. Public include paths and definitions propagate through public dependency chains; private settings do not escape their module. Every dependency gets a native project reference for build ordering. Windows executables explicitly link each selected compiled dependency and its system libraries once; header-only modules do not invent library inputs. CMake expresses public/private dependencies with native target links, preserving compile-setting visibility and transitive static-library linking. The X11 system library resolves through `find_package(X11)` and `X11::X11`. Choose backend dependencies and platform entry source directories through `BuildContext.Platform`, independently of the generator host OS. The model is finalized before generation and can later be reused by a native executor.

Native entry functions can live in a separate module while the executable entry module remains the product's configuration owner. `LinkWholeArchive` opts that static archive into full inclusion: Windows emits a scoped `/WHOLEARCHIVE:<path>` option, and Linux uses the CMake `LINK_LIBRARY:WHOLE_ARCHIVE` dependency feature (requiring CMake 3.24+). Other archives retain normal linking. Header-only modules and executable entry modules cannot request this flag for themselves. CRT startup is retained; the generator does not bypass it with a custom `/ENTRY` address. See [MSVC whole-archive](https://learn.microsoft.com/en-us/cpp/build/reference/wholearchive-include-all-library-object-files) and [CMake 3.24 link-library features](https://cmake.org/cmake/help/v3.24/release/3.24.html).

## Generated files

| Location | Contents |
| --- | --- |
| `<ProjectRoot>/<name>.sln` | Editing solution, ignored by Git |
| `Artifacts/Projects/<Target>/<ModuleId>/` | Native `.vcxproj` and `.filters` |
| `Artifacts/Projects/<Target>/Linux/x64/<Configuration>/CMakeLists.txt` | Generated Linux build description |
| Memory only | Rule DLL and portable PDB images; no temporary `.csproj` or rule output files |
| `Artifacts/Bin/<Target>/Windows/x64/<Configuration>/<ModuleId>/` | Temporary native static libraries |
| `Artifacts/Obj/<Target>/Windows/x64/<Configuration>/<ModuleId>/` | Native intermediates |

Native file items and project references are registered once without configuration conditions, as required by Visual Studio's C++ project system. Files from all supported configurations remain visible; source files outside the active configuration use `ExcludedFromBuild` metadata. The `.filters` file uses the same file list. Module and target definition files are visible according to the ownership and entry-module rules above, without extra filter folders.

GUIDs depend on logical identities and project-relative tool paths, so moving the repository does not change them. Files and entries are ordered deterministically. Unchanged generated files are left untouched. Regeneration replaces the current root solution with the selected target; projects from previous targets may remain unused under Artifacts. The generator does not recursively clean output directories or remove user files.

Windows native projects build through MSBuild. The target entry project appears first among native solution projects, making it convenient to select for debugging; no per-user Visual Studio startup settings are written. Dependency libraries remain separate; they are not merged into static-library target archives. Linux uses generated, single-configuration CMake projects. Their paths are relative to the owning root, so Windows can generate them and WSL can build them without running a Windows binary as the editor. Linux generation leaves the Windows solution untouched.

For a generic Linux target (after generation), configure and build inside Linux:

```sh
cmake -S Artifacts/Projects/<Target>/Linux/x64/Debug -B Artifacts/Obj/<Target>/Linux/x64/Debug/CMake -DCMAKE_CXX_COMPILER=clang++
cmake --build Artifacts/Obj/<Target>/Linux/x64/Debug/CMake --parallel
```

This remains a bootstrap mapping of modules to static archives plus an optional entry executable. Native compiler scheduling is handled by MSBuild/CMake, not a new BuildTool native executor. DLL/shared-library targets, packaging, bindings, cross-project engine/game resolution, and Android/macOS/iOS backends remain future work.

The implementation is kept in one tool project, separated into `Rules` (public API), `ProjectModel` (compilation, validation, evaluated data), and `Generation` (Visual Studio output). A separate library can be extracted when another tool needs this API.

## Tests

`Source/Tools/BuildTool.Tests/BuildTool.Tests.csproj` is an authored C# xUnit test project, automatically discovered alongside BuildTool and generated under the `Tools` solution folder. Its project reference ensures the tool is built in the selected configuration. Test Explorer and `dotnet test` discover the tests through the Visual Studio adapter:

```powershell
dotnet test Source/Tools/BuildTool.Tests/BuildTool.Tests.csproj
```

The generation tests exercise the actual CLI, including rule compilation without dotnet on PATH, dependency exports and validation, file/filter consistency, target ownership, and repeatable generation. Direct compiler tests also cover concurrent/repeated isolated loads, host references and imports, diagnostics, and cancellation. They launch the referenced BuildTool assembly using the test output's runtime configuration, without assuming Debug or Release output paths. Every fixture owns a unique directory with spaces under `Artifacts/Tests/BuildTool/` and deletes it after execution. Test results are written under `Artifacts/TestResults/BuildTool.Tests/`. Tests require the .NET SDK and their NuGet packages, and do not require a Python runtime or native compiler.

Building the solution compiles the test project; running tests is a separate action. BuildTool has no dependency on xUnit or the test project.

Linux generation tests also verify portable paths, stable output, per-configuration rules, backend/source selection, header-only modules, and executable links. These tests inspect generated files and do not need an X server.
