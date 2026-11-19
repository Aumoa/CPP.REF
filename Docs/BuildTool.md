# BuildTool project generation

## Bootstrap script

From a fresh checkout, run `./Scripts/GenerateProjects.ps1` in PowerShell to restore/build BuildTool from its tracked `.csproj` and generate the Windows `EditorEngine` solution. Only PowerShell and the .NET 11 SDK are needed for generation; the first tool restore needs NuGet feed access or a populated package cache. No generated solution, C++ compiler or shader compiler is required. The script resolves the engine root relative to itself and restores the caller's working directory on success or failure.

Use `-Target Core` for another target, or `-Platform Linux` to generate diagnostic plans while preserving the Windows solution. It does not build native modules. Direct BuildTool invocation remains available below.

## Command

```powershell
dotnet run --project Source/Tools/BuildTool/BuildTool.csproj -- generate --project . --target Core
```

`--project` accepts a directory or `libe.project.json`. It is resolved relative to the command's working directory; paths inside the manifest are relative to the manifest, and rule directories are relative to the rule file. `--target` is required. Optional `--platform Windows|Linux` (default host OS) and `--architecture x64` select the backend. Windows emits Visual Studio files; Linux emits per-configuration diagnostic build-plan.json files. Unsupported values fail explicitly. `--help` describes the command.

Generation does not require Visual Studio to be installed. Windows builds require Visual Studio MSVC and a Windows SDK. Linux builds require a C++23 Clang/GCC compiler, ar, and the system libraries requested by the selected modules. The .NET 11 SDK bootstraps BuildTool and restores its Microsoft.CodeAnalysis.CSharp dependency. The built tool compiles rules directly with Roslyn against its .NET 11 runtime; generation does not invoke an SDK compiler or require Visual Studio.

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

Source files are read asynchronously and parsed through Parallel.ForEachAsync, bounded by the host processor count. Syntax trees retain source order despite parallel work. The CPU-bound emit runs on the thread pool with Roslyn's concurrentBuild and deterministic options enabled. Compiler warnings and errors are sorted by source location and diagnostic ID; errors include the source file, line/column, and compiler code. Cancellation flows from Ctrl+C through reading, parsing, emit, and rule binding. Rule evaluation and IDE file generation remain sequential; native execution is described in [NativeBuild.md](NativeBuild.md).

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
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        GenerateBindings = false,
    };
}
```

`BuildContext` carries the project directory, module directory, target name, platform, architecture, configuration, and the selected target output kind (`OutputKind`). Rule evaluation returns an immutable `ModuleDefinition`, containing immutable arrays. Rules describe data and must not compile, generate, or perform other side effects. They are trusted executable C# code, with the same privileges as BuildTool.

| Property | Default | Purpose |
| --- | --- | --- |
| `Id` | Required | Explicit qualified module identity |
| `Role` | Required | Runtime, Editor, or Tool |
| `SourceDirectories` | `["Private"]` | Recursively scan native sources: `.c`, `.cpp`, `.cc`, `.cxx`, and macOS Objective-C++ `.mm` |
| `SourceFiles` | `[]` | Explicit native files, merged and deduplicated with directory discovery |
| `DisabledWarnings` | `[]` | Local warning exclusions; numeric MSVC codes or Linux warning names |
| `PublicIncludePaths` | `[]` | Module and consumer include directories |
| `PrivateIncludePaths` | `[]` | Module-only include directories |
| `TestPaths` | `[]` | Test directories shown in IDE projects, not compiled by default |
| `PublicDependencies` | `[]` | Dependencies whose public settings also reach consumers |
| `PrivateDependencies` | `[]` | Dependencies whose public settings reach this module only |
| `PublicDefinitions` | `[]` | Preprocessor definitions exported to consumers |
| `PrivateDefinitions` | `[]` | Preprocessor definitions for this module only |
| `SystemLibraries` | `[]` | Platform system library names (e.g. `user32.lib`, `X11`); no paths or build expressions |
| `Frameworks` | `[]` | Apple SDK framework names (e.g. `Foundation`, `Cocoa`); supported only on macOS |
| `LinkWholeArchive` | `false` | Opt a compiled dependency archive into full inclusion when linking an executable; used by Launch for native entry points |
| `GenerateBindings` | `false` | Explicitly rejected when true until binding generation exists |

Directory paths are module-relative and must remain inside the owning project. Missing directories contribute no files. Modules with headers and no sources are header-only: Visual Studio represents them as Makefile editing projects without a native archive. They may export public dependencies and definitions, but cannot declare private dependencies, private definitions, system libraries, or whole-archive linking. Empty modules are rejected. Header-only status must remain stable across configurations. `.h`, `.hpp`, `.inl`, and `.inc` files in source/include directories appear in the IDE. Public C++ source and files under `TestPaths` are shown without adding them to native compilation unless selected by `SourceDirectories`. C++23 and common warning/runtime options are backend defaults, rather than duplicated Core settings. Definitions and directories can vary by configuration; selected module IDs and roles must stay stable across Debug and Release.

The evaluator validates all discovered modules for unique IDs, unknown dependencies, cycles, and direct or transitive Runtime-to-Editor dependencies before writing IDE files. Public include paths and definitions propagate through public dependency chains; private settings do not escape their module. Every dependency gets a native project reference for browsing; BuildTool owns build ordering. Windows executables explicitly link each selected compiled dependency and its system libraries once; header-only modules do not invent library inputs. Public/private dependency visibility is shared by generation and execution. Linux system library names become -l options; modules select platform sources through BuildContext.Platform, independently of the generator host OS. The finalized model is shared by the native executor and IDE generator.

Native entry functions can live in a separate module while the executable entry module remains the product's configuration owner. `LinkWholeArchive` opts that static archive into full inclusion: Windows emits a scoped `/WHOLEARCHIVE:<path>` option, and Linux passes scoped `--whole-archive`/`--no-whole-archive` options. Other archives retain normal linking. Header-only modules and executable entry modules cannot request this flag for themselves. CRT startup is retained; the generator does not bypass it with a custom `/ENTRY` address. See [MSVC whole-archive](https://learn.microsoft.com/en-us/cpp/build/reference/wholearchive-include-all-library-object-files) and [GNU ld options](https://sourceware.org/binutils/docs/ld/Options.html).

## Generated files

| Location | Contents |
| --- | --- |
| `<ProjectRoot>/<name>.slnx` | Editing solution, ignored by Git |
| `Artifacts/Projects/<Target>/<ModuleId>/` | Native `.vcxproj` and `.filters` |
| `Artifacts/Projects/<Target>/<Platform>/x64/<Configuration>/build-plan.json` | Diagnostic evaluated plan (project-relative paths) |
| Memory only | Rule DLL and portable PDB images; no temporary `.csproj` or rule output files |
| `Artifacts/Bin/<Target>/<Platform>/x64/<Configuration>/<ModuleId>/` | Native archives, executables, and Windows PDBs |
| `Artifacts/Obj/<Target>/<Platform>/x64/<Configuration>/<ModuleId>/` | Native intermediates |

Native file items are registered once without configuration conditions, as required by Visual Studio's C++ project system. Native ProjectReference items are omitted because Visual Studio otherwise schedules module projects independently of BuildTool. Files from all supported configurations remain visible; source files outside the active configuration use `ExcludedFromBuild` metadata. The `.filters` file uses the same file list. Module and target definition files are visible according to the ownership and entry-module rules above, without extra filter folders.

GUIDs depend on logical identities and project-relative tool paths, so moving the repository does not change them. Files and entries are ordered deterministically. Unchanged generated files are left untouched. Regeneration replaces the current root solution with the selected target; projects from previous targets may remain unused under Artifacts. The generator does not recursively clean output directories or remove user files.

Generate the root `.slnx` directly as XML using the [official solution schema](https://github.com/microsoft/vs-solutionpersistence/blob/main/src/Microsoft.VisualStudio.SolutionPersistence/Serializer/Xml/Slnx.xsd). Folder paths preserve the virtual hierarchy; the manifest is a File under its owning folder. Explicit Debug/Release build types and x64 solution platform map native projects to x64 and C# tools to Any CPU. Non-entry native projects use Build Project="false". A BuildDependency from the entry project to BuildTool preserves bootstrap ordering without adding native dependency projects. No legacy `.sln` generation or conversion command is required.

Windows projects use the Makefile configuration and NMake command properties to dispatch Build/Rebuild/Clean to BuildTool. The selected entry is the only native project enabled for the default solution build; individual module requests include their dependency closure. The entry project requests the whole target without --module. Other module projects pass --module only for explicit individual builds. No native project references are emitted; the dependency graph belongs to BuildTool. IntelliSense settings use the executor's ModuleSettings exports. The entry appears first among native projects for debugging convenience; no per-user startup settings are written. Linux generation leaves the Windows solution untouched.

The native executor uses the evaluated definitions directly; it never consumes build-plan.json or IDE files as authoritative inputs. It writes actual compiler arguments to Artifacts/Projects/<Target>/<Platform>/x64/<Configuration>/compile_commands.json. See [NativeBuild.md](NativeBuild.md) for commands, installation discovery, action scheduling, and incremental state.

The implementation remains in one tool project, separated into Rules (public API), ProjectModel (evaluation), Generation (editing/diagnostics), Installations (toolchains), and Execution (scheduling/cache/processes). A separate library can be extracted when another tool needs the API.

## Tests

`Source/Tools/BuildTool.Tests/BuildTool.Tests.csproj` is an authored C# xUnit test project, automatically discovered alongside BuildTool and generated under the `Tools` solution folder. Its project reference ensures the tool is built in the selected configuration. Test Explorer and `dotnet test` discover the tests through the Visual Studio adapter:

```powershell
dotnet test Source/Tools/BuildTool.Tests/BuildTool.Tests.csproj
```

The generation tests exercise the actual CLI, including rule compilation without dotnet on PATH, dependency exports and validation, file/filter consistency, target ownership, and repeatable generation. Direct compiler tests also cover concurrent/repeated isolated loads, host references and imports, diagnostics, and cancellation. They launch the referenced BuildTool assembly using the test output's runtime configuration, without assuming Debug or Release output paths. Every fixture owns a unique directory with spaces under `Artifacts/Tests/BuildTool/` and deletes it after execution. Test results are written under `Artifacts/TestResults/BuildTool.Tests/`. Generation and Roslyn tests require the .NET SDK and their NuGet packages. Direct native integration tests also require the host C++ toolchain; no Python runtime is used.

Building the solution compiles the test project; running tests is a separate action. BuildTool has no dependency on xUnit or the test project.

Linux generation tests also verify portable paths, stable output, per-configuration rules, backend/source selection, header-only modules, and executable plans. Generation tests inspect generated files and do not need an X server.

## Third-party source imports

ThirdPartyRules and ModuleRules use the same native graph and common NativeDefinition settings. Third-party identity adds pinned versions and solution browsing policy. `ThirdPartyRules.FromCMake` can import an explicitly selected source-list variable from one CMake file, then record overrides supply include/feature settings and local warning exclusions. It never runs CMake. See [CMakeImport.md](CMakeImport.md) for the supported subset and its explicit limitations.

### Third-party editing projects

ThirdParty dependencies with native sources appear as NMake projects under `ThirdParty`. Their display names omit the `ThirdParty.` prefix (for example `fmt`, `FreeType`, `stb`); full IDs remain authoritative for project paths, GUIDs, native outputs and `--module` arguments. Individual builds delegate to BuildTool. They are excluded from default solution builds and emit no native ProjectReference items, so the selected entry still requests the target once. Include paths, definitions and local warning exclusions are available from the same evaluated native settings.

Header/resource-only dependencies, such as Abel, remain solution folders/items under `ThirdParty/<name>/`. The files selected by SolutionDirectories and SolutionFiles remain visible in either representation, including licenses and CMakeLists.txt. Project filters preserve relative source directories. Source files shown only for browsing receive ExcludedFromBuild metadata for each configuration; their presence in a project never changes BuildTool source membership. Generated files under Artifacts remain excluded.
