# BuildTool project generation

## Bootstrap script

From a fresh checkout, use `./Scripts/GenerateProjects.ps1` on Windows or `./Scripts/GenerateProjects.sh` on Linux/macOS. The scripts locate the project relative to themselves, so they also work from another current directory. They bootstrap the tracked BuildTool `.csproj` using .NET 11; the first restore needs NuGet access or a populated package cache. The shell script also checks the standard user-local .NET installation if PATH has no suitable SDK.

Windows defaults to Visual Studio; Linux/macOS scripts default to VS Code. Examples:

```bash
./Scripts/GenerateProjects.sh
./Scripts/GenerateProjects.sh --configuration Release
./Scripts/GenerateProjects.sh --target Core --compiler clang
```

```powershell
./Scripts/GenerateProjects.ps1
./Scripts/GenerateProjects.ps1 -Ide vscode -Configuration Debug
./Scripts/GenerateProjects.ps1 -Platform Linux -Ide plan
```

## Command

```bash
dotnet run --project Source/Tools/BuildTool/BuildTool.csproj -- generate --project . --target EditorEngine --ide vscode --configuration Debug
```

`--project` accepts a directory or a `*.libeproj` manifest for an engine or game. Directory lookup checks only the specified root. Pass a file explicitly if the directory contains several manifests. Paths inside definitions remain relative to their definition files. `--target` is required for generation and builds. `--platform Windows|Linux|MacOS|Android|iOS|iOSSimulator` defaults to the host. The selected target platform determines the default and supported architecture, x64 for Windows/Linux and arm64 for Apple targets and Android. See the [iOS native smoke build](NativeBuild.md#ios-arm64) for the device and simulator SDKs. See the [Android native smoke build](NativeBuild.md#android-arm64) for NDK setup and limits.

On Android, `Executable` builds a console program and `WindowedExecutable` builds a NativeActivity library. Use `package --platform Android` on the latter for a [Development APK](NativeBuild.md#android-development-apk) signed with a local test key.

On iOS, `package` defaults to Development and produces a [UIKit app bundle](NativeBuild.md#ios-development-app) from a native `WindowedExecutable` game. The simulator bundle is ad hoc signed. The device bundle is unsigned.

BuildTool and the generated standalone native and Script projects default to `Development`. Visual Studio uses the active solution configuration. MSBuild's solution entry point chooses `Debug` when it exists and no configuration is passed. Use `/p:Configuration=Development` to select it explicitly for a solution build. See [native build configurations](NativeBuild.md#commands-and-host-selection).

`--ide visualstudio|vscode|plan` selects output. Direct CLI generation retains its earlier default: Visual Studio for Windows, diagnostic plans otherwise. Scripts select VS Code explicitly on Linux/macOS. All modes emit diagnostic build-plan.json files for all four configurations. Visual Studio emits the root `.slnx` without requiring a C++ compiler. Plan mode requires no native toolchain and preserves existing editing entry points. VS Code generation accepts `--configuration Debug|DebugGame|Development|Release` (default Development) and `--compiler default|clang|gcc` where supported; these options are rejected for the other generators. It requires the matching native host/toolchain; run Linux generation inside Linux/WSL and macOS generation on macOS.

## Initialize an external game

See [Connect a game's native Play session](PlayInEditor.md) to run game logic
from an external project's editor target.

Run BuildTool from the engine checkout and give it a new or empty directory. Use `--name` when the game name differs from the directory name or the directory name contains spaces.

```powershell
dotnet run --project Source/Tools/BuildTool/BuildTool.csproj -- init --project 'D:/Games/My Game' --name MyGame
& 'D:/Games/My Game/Scripts/GenerateProjects.ps1' -EnginePath .
```

On Linux and macOS, run `bash '/path/to/My Game/Scripts/GenerateProjects.sh' --engine-path '/path/to/libeEngine'` to generate a Development VS Code workspace. The PowerShell script generates a Visual Studio solution on Windows and a VS Code workspace on Linux/macOS. Both scripts find the game from the script location. Engine paths can be provided on the command line or in the local `LIBE_ENGINE_PATH` environment variable. By default they look for a sibling directory named `libeEngine`.

Initialization writes the game manifest, `MyGame.Game` module, `MyGame` editor target, `MyGamePlayer` standalone target, and `MyGameServer` dedicated server target. It also creates the native and managed player entry points, the scripts, an Assets directory, an empty `ProjectSettings/BuildSettings.yaml` scene list and Git rules. Open and save a scene in the editor, then add it to Build Settings to choose the first scene for the standalone game. The game's authored files can be tracked while editing projects and build outputs are generated locally.

## Build a dedicated server

A new game shares its entry module and scene factory between player and server.
For an existing game, add `Targets/MyGameServer.Target.json` and adapt the names.

```json
{
  "schemaVersion": 1,
  "name": "MyGameServer",
  "type": "Server",
  "outputKind": "Executable",
  "entryModule": "MyGame.Game",
  "scriptEntryPoint": "LibeGame.PlayerStartup"
}
```

In the game's module rules, select Launch for both executable targets.

```csharp
PrivateDependencies = context.Target == "MyGamePlayer" || context.TargetType == TargetType.Server
    ? ["libe.Engine", "libe.Launch"]
    : ["libe.Engine"],
```

Keep editor, rendering and window-specific dependencies out of the server graph.
BuildTool rejects Editor modules and shader compilation on server targets. Omit
`scriptEntryPoint` for native-only startup. A shared C# startup can use
`#if LIBE_SERVER` to skip client setup. A separate startup can register the
same scene factory. Existing targets without `type` use `TargetType.Default`,
including console tools.

Run these commands from the engine root on the target host. On Linux, substitute
`Linux` for `Windows` and use the host's project path.

```powershell
dotnet run --project Source/Tools/BuildTool -- build --project ../MyGame --engine . --target MyGameServer --platform Windows --configuration Development
dotnet run --project Source/Tools/BuildTool -- package --project ../MyGame --engine . --target MyGameServer --platform Windows --configuration Development
```

The packaged Windows executable in this example is
`../MyGame/Artifacts/Packages/MyGameServer/Windows/x64/Development/MyGame.Game/MyGame.Game.exe`.
Linux omits the `.exe` extension. Keep the entire package together.
See [server execution](PlatformBootstrap.md#dedicated-server) for shutdown and tick timing.
To exchange datagrams, opt into [UDP networking](Networking.md) in the consuming module.
Starting a server alone does not bind a port.

## Build and open a game in the editor

The generated editor target is defined in the game's `Targets/` directory:

```json
{
  "schemaVersion": 1,
  "name": "MyGame",
  "outputKind": "WindowedExecutable",
  "entryModule": "libe.EditorEngine",
  "scriptEntryPoint": "libe.EditorStartup",
  "additionalModules": ["MyGame.Game"],
  "startupModule": "MyGame.Game"
}
```

Select a source-engine checkout with `--engine`. The option accepts the engine directory or its manifest and is preserved by generated commands.

```powershell
dotnet run --project Source/Tools/BuildTool/BuildTool.csproj -- generate --project 'D:/Games/My Game' --engine . --target MyGame --platform Windows
dotnet run --project Source/Tools/BuildTool/BuildTool.csproj -- build --project 'D:/Games/My Game' --engine . --target MyGame --platform Windows
```

The target selects the dependency closures of its executable entry and each `additionalModules` root. Rules resolve authored inputs within their owning project. One BuildTool invocation builds the selected engine and game modules, with generated reflection, managed assemblies and native outputs written under the game's `Artifacts/`. Visual Studio places the modules under their respective Engine and Game folders. An optional `startupModule` selects a Game module in the editor target as the Visual Studio startup project and assigns it the whole-target build. The editor entry module still owns the executable. Visual Studio and VS Code pass `--project <absolute manifest path>` to the executable. Editor startup opens the version 3 Game manifest and attaches a new in-memory scene with a default camera to the workspace. No scene file is created at startup. Content loading and interactive project selection remain future work.

## VS Code workflow

Open the generated root `<ProjectName>.code-workspace` (for this engine, `libeEngine.code-workspace`). Install the recommended clangd, C# and CodeLLDB extensions; Windows instead recommends the Microsoft C++ debugger. clangd itself must be installed or downloaded through its extension. The physical source tree remains visible, including Tests, module/target rules and authored C# projects; this does not recreate Visual Studio's virtual solution folders. C# tool projects continue to use their authored `.csproj` files.

- Default build (`Ctrl+Shift+B`), rebuild, clean and regenerate tasks use process arguments rather than shell command strings, including for paths with spaces or non-ASCII characters. Each requests the whole selected target once through BuildTool.
- Executable targets have an F5 launch configuration with a matching pre-launch build; static-library targets have no launch configuration. The configuration uses a bare executable on macOS, consistent with current build outputs.
- clangd uses `Artifacts/Projects/<Target>/<Platform>/<Architecture>/<Configuration>/compile_commands.json`. Source languages, exported includes/defines, warnings and compile flags share the native build path. Environment-only SDK/include paths are made explicit in the database. The selected Unix compiler is allowlisted for clangd's system-header query.
- Reflection headers and `.gen.cpp` files are generated for the selected configuration before writing the database. Generation compiles no native source and no shaders. Shader-generated headers become available after the first native build.
- Generated artifacts are hidden from Explorer and its file watcher. Authored `.vscode` settings are not written. Root workspace and supporting databases are ignored by Git.
- Regeneration replaces the generated workspace. Keep personal settings in user/local `.vscode` settings, and regenerate to select a different target, configuration, compiler or host. A shared checkout has one active root workspace; native output and database partitions remain separate.
- On WSL, run the shell script inside WSL and open the workspace with VS Code connected to WSL. Linux paths and its compiler/debugger are intentional; opening that generated workspace as a normal Windows workspace is unsupported.
- C++ module/header-unit tooling, CMake generation, CLion-specific tasks and Xcode projects are not introduced.

The C# `VisualStudioCodeTests` integration suite checks Debug/Release generation in paths with spaces and Korean characters, propagated settings, C17/C++23 commands, executable/static target launches, stable regeneration and database preservation after a module-only build. It builds a small real target with the host toolchain and compares the generated database with the build output.

## Manifest version 3

The engine's authored manifest contains only project-level metadata:

```json
{
  "schemaVersion": 3,
  "name": "libeEngine",
  "owner": "Engine"
}
```

All shown fields are required. A Game manifest can also specify `playerTarget` to select its standalone executable for editor builds and for `package` without an explicit target. BuildTool rejects unknown properties and unsupported schema versions. Use `<Name>.libeproj` and set `owner` to `Engine` or `Game`. For a version 3 `libe.project.json`, rename the file to `<Name>.libeproj` and update any explicit command paths. The manifest is displayed once as a Solution Item under the owning Engine or Game solution folder. Future engine requirements and plugin/feature selection belong at project scope when those features are implemented.

Version 3 replaces version 2's `modules`, `targets`, and `tools` registration arrays with convention-based discovery. Remove those arrays when migrating; do not keep duplicate lists of definitions in the manifest.

## Definition discovery

| Item | Search location |
| --- | --- |
| C++ module rules | `Source/**/*.Module.cs` |
| Product targets | `Targets/**/*.Target.json` |
| Authored C# tools and test projects | `Source/Tools/**/*.csproj` |

Discovered files are sorted by ordinal path for deterministic processing. Search excludes directories named `Artifacts`, `bin`, `obj`, `.git`, or `.vs` (case-insensitively), reparse points, and subtrees with their own project manifest. Searches do not extend into ThirdParty, Samples, or arbitrary directories outside the owning project. At least one module and target must be found; projects with no C# tools are allowed.

For each `<RuleName>.Module.cs`, the compiled assembly must contain exactly one public, concrete, non-generic `ModuleRules` class named `<RuleName>` with a public parameterless constructor. Namespaces are allowed, but the simple rule class names must be unique within the project so file/type matching is unambiguous. The returned module `Id` is the logical identity, independent of the rule file and class name. Each concrete rule class must have its own matching file.

Discovery identifies available definitions, rather than selecting all discovered modules for compilation. The selected target's `entryModule` and module dependency graph continue to determine which native projects are generated. C# tools and tests retain source membership and references in their authored `.csproj` files and appear under Tools automatically. No load-phase metadata or plugin system is introduced by discovery.

## Rules compilation and lifetime

BuildTool follows CPP.REF's Roslyn-based compiler approach: create syntax trees, resolve metadata references, build a CSharpCompilation, then emit an assembly and portable PDB. It uses Microsoft.CodeAnalysis.CSharp 4.13 with the explicit C# 13 language baseline. Framework imports, .NET 11 framework symbols, nullable checking, and Release optimization preserve the previous rules project's supported defaults. The generated import source exists only in memory.

Source files are read asynchronously and parsed through Parallel.ForEachAsync, bounded by the host processor count. Syntax trees retain source order despite parallel work. The CPU-bound emit runs on the thread pool with Roslyn's concurrentBuild and deterministic options enabled. Compiler warnings and errors are sorted by source location and diagnostic ID; errors include the source file, line/column, and compiler code. Cancellation flows from Ctrl+C through reading, parsing, emit, and rule binding. Rule evaluation and IDE file generation remain sequential; native execution is described in [NativeBuild.md](NativeBuild.md).

Metadata references are cached immutable references to the host's trusted framework assemblies and the BuildTool API. Rules cannot implicitly reference arbitrary NuGet dependencies merely because they are loaded by the host. Compilation produces DLL/PDB byte images in memory, without a compiler subprocess, temporary rules project, output-directory contention, or persistent assembly cache.

Each result loads into a separate collectible AssemblyLoadContext that shares the host's ModuleRules and ModuleDefinition types. Evaluation returns only the immutable host model, after which the context is marked for unloading. Independent and repeated compilations can therefore coexist with the same assembly/type names. Unloading is cooperative and completes once reflection metadata and rule instances are no longer referenced; rules must still obey the no-side-effects contract.

A framework-dependent .NET 11 host and the packaged Roslyn assemblies are required at generation time. The .NET SDK is needed to build BuildTool, tools/tests and standalone SDK editing projects; Rules and target managed assemblies compile directly with Roslyn. Target assemblies additionally require the .NET 11 targeting pack. Old ignored Rules.csproj outputs from earlier versions are no longer used.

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

The four fields shown above are required. Target names must be unique within the project; unknown properties, unsupported versions/output kinds, and unknown entry modules are rejected. Target schema version 1 is unchanged by the move to manifest schema version 3.

Each target identifies a product through its name, output kind, and entry module. `outputKind` supports `StaticLibrary`, `Executable` (console), and `WindowedExecutable` (Windows GUI; a normal executable on Linux). For executable products, the entry module becomes an executable and compiled dependencies normally remain separate static libraries. A Windows Game editor can set `nativeGameModule` to a module listed in `additionalModules` to build it as an independently linked DLL. See [native game DLL builds](NativeBuild.md#native-game-dlls-for-a-windows-editor-target). Header-only modules produce no binary. An executable entry must contain C++ sources. The entry module and its dependency closure are selected for generation; unrelated modules are omitted. Platform, architecture, and configuration remain request context. Each Windows solution still contains one selected target with four configurations; discovering multiple targets does not enable simultaneous multi-target solution builds.

## Target ownership and IDE placement

Module rules describe a reusable source/dependency unit; targets describe products assembled from an entry module and its dependencies. Targets belong to the engine or game project and are discovered beneath its Targets directory, with separate definition files so each file can appear beside its product's entry module in the IDE.

- A native project displays its own `*.Module.cs` and every discovered target whose `entryModule` matches that module, directly at the project root with no filter folder.
- Dependency modules do not inherit their consumer's target file. Multiple targets sharing one entry module appear together in that entry module's project.
- Target files for modules outside the selected graph are omitted from the solution.
- The selected project manifest appears once as a Solution Item in the existing `Engine` or `Game` solution folder, even when the entry module is a Tool.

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
    };
}
```

`BuildContext` carries the project directory, module directory, target name, platform, architecture, configuration, and the selected target type (`TargetType`) and output kind (`OutputKind`). `NativeGameModule` gives the target's reloadable module ID when configured. Rule evaluation returns an immutable `ModuleDefinition`, containing immutable arrays. Rules describe data and must not compile, generate, or perform other side effects. They are trusted executable C# code, with the same privileges as BuildTool.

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
| `OptionalPrivateDependencies` | `[]` | Private dependencies enabled when already selected by the target |
| `PublicDefinitions` | `[]` | Preprocessor definitions exported to consumers |
| `PrivateDefinitions` | `[]` | Preprocessor definitions for this module only |
| `SystemLibraries` | `[]` | Platform system library names (e.g. `user32.lib`, `X11`); no paths or build expressions |
| `Frameworks` | `[]` | Apple SDK framework names for macOS and iOS |
| `LinkWholeArchive` | `false` | Opt a compiled dependency archive into full inclusion when linking an executable; used by Launch for native entry points |
| `ManagedReferences` | `[]` | Explicit managed dependencies by native owner module ID; every non-Core pair also references CoreObject's C# Core |
| `BindingMappings` | `[]` | Public manual type/converter declarations; see [bindings](Bindings.md) |

Directory paths are module-relative and must remain inside the owning project. Missing directories contribute no files. Modules with headers and no sources are header-only: Visual Studio represents them as Makefile editing projects without a native archive. They may export public dependencies and definitions, but cannot declare private dependencies, private definitions, system libraries, or whole-archive linking. Empty modules are rejected. Header-only status must remain stable across configurations. `.h`, `.hpp`, `.inl`, and `.inc` files in source/include directories appear in the IDE. Public C++ source and files under `TestPaths` are shown without adding them to native compilation unless selected by `SourceDirectories`. C++23 and common warning/runtime options are backend defaults, rather than duplicated Core settings. Definitions and directories can vary by configuration; selected module IDs and roles must stay stable across configurations.

The evaluator validates all discovered modules for unique IDs, unknown dependencies, cycles, and direct or transitive Runtime-to-Editor dependencies before writing IDE files. Public include paths and definitions propagate through public dependency chains; private settings do not escape their module. Each selected module has a native editing project for browsing; no native ProjectReference items are emitted. BuildTool owns build ordering. Windows executables explicitly link each selected compiled dependency and its system libraries once; header-only modules do not invent library inputs. Public/private dependency visibility is shared by generation and execution. Linux system library names become -l options; modules select platform sources through BuildContext.Platform, independently of the generator host OS. The finalized model is shared by the native executor and IDE generator.

Native entry functions can live in a separate module while the executable entry module remains the product's configuration owner. `LinkWholeArchive` opts that static archive into full inclusion: Windows emits a scoped `/WHOLEARCHIVE:<path>` option, and Linux passes scoped `--whole-archive`/`--no-whole-archive` options. Other archives retain normal linking. Header-only modules and executable entry modules cannot request this flag for themselves. CRT startup is retained; the generator does not bypass it with a custom `/ENTRY` address. See [MSVC whole-archive](https://learn.microsoft.com/en-us/cpp/build/reference/wholearchive-include-all-library-object-files) and [GNU ld options](https://sourceware.org/binutils/docs/ld/Options.html).

For example, mobile Launch declares `OptionalPrivateDependencies = ["libe.Engine"]`.
BuildTool follows required dependencies from the entry and all additional roots.
It then adds each selected optional module to the declaring module's private dependencies.
Launch receives the Engine headers and exported definitions in a game while standalone
RHI probes stay small. RenderCore uses the same rule for ToonRendering. Optional names
must resolve and obey the usual cycle, role and ownership checks. Reflection requires
a mandatory dependency path to CoreObject.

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

Generate the root `.slnx` directly as XML using the [official solution schema](https://github.com/microsoft/vs-solutionpersistence/blob/main/src/Microsoft.VisualStudio.SolutionPersistence/Serializer/Xml/Slnx.xsd). Folder paths preserve the virtual hierarchy; the manifest is a File under its owning folder. Explicit build types and x64 solution platform map native projects to x64 and C# tools to Any CPU. Non-entry native projects use Build Project="false". A BuildDependency from the entry project to BuildTool preserves bootstrap ordering without adding native dependency projects. No legacy `.sln` generation or conversion command is required.

Windows projects use the Makefile configuration and NMake command properties to dispatch Build/Rebuild/Clean to BuildTool. The startup project is the only native project enabled for the default solution build. It and the executable entry project request the whole target without `--module`. Other native projects build their dependency closure through `--module`. BuildTool owns the dependency graph. IntelliSense settings use the executor's ModuleSettings exports. Linux generation leaves the Windows solution untouched.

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

Header/resource-only dependencies, such as Noto Sans, remain solution folders/items under `ThirdParty/<name>/`. The files selected by SolutionDirectories and SolutionFiles remain visible in either representation, including licenses and CMakeLists.txt. Project filters preserve relative source directories. Source files shown only for browsing receive ExcludedFromBuild metadata for each configuration; their presence in a project never changes BuildTool source membership. Generated files under Artifacts remain excluded.


## Managed pairs and manual mappings

CoreObject and its direct/transitive native dependents automatically receive generated C# projects. CoreObject provides assembly `libe.Core`; other assemblies use their native module IDs. Native Core and Numerics have no managed pairs. No GenerateBindings switch remains. Sources such as `CoreObject/Scripts/AssemblyInfo.cs` are tracked, but the managed project is generated and ignored. C# Core contains the authored Object and numerical types. Reflected modules receive partial C# classes with mapped inheritance and parameterless native constructor bindings for Object-derived types. Desktop startup hosting and public instance LIBEFUNCTION wrappers for primitives and declared manual values, including LIBEFUNCTION(Property) accessor properties, are implemented; richer member signatures remain future work.

Authored C# source locations are configured only through `ModuleRules.ScriptsPath`, a getter-only collection initially containing `Scripts`. Use `ScriptsPath.Add("ExtraScripts")` in the Rules constructor or Evaluate method to add module-relative files/directories; use Clear before Add to replace the default. After Evaluate, BuildTool freezes the collection into the read-only model used by both compilation and IDE generation. ModuleDefinition has no public source-path setter. A missing default Scripts directory contributes no authored C# files; explicitly added other paths must exist. Only selected source roots are scanned; there is no fallback to Managed or arbitrary module directories. Source traversal skips output directories, nested projects and reparse points. Use `ManagedReferences = ["MyGame.Other"]` for additional managed references; IDs name native owners, so refer to `libe.CoreObject` to select C# Core. Referenced providers must already be in the selected native target graph. Native dependencies do not automatically become managed references. Unknown providers, cycles, Runtime-to-Editor dependencies and declarations on ineligible modules are rejected.

For an additional source directory:

```csharp
public sealed class Gameplay : ModuleRules
{
    public Gameplay()
    {
        ScriptsPath.Add("ExtraScripts");
    }

    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "MyGame.Gameplay",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        PublicDependencies = ["libe.CoreObject"],
    };
}
```

Stable `.Script.csproj` files live in `Artifacts/Generated/Bindings/<Target>/<Platform>/<Architecture>/Projects/<Module>/`. They select configuration-specific authored inputs and generated source globs using configuration conditions. Generated C# lives in the sibling `<Configuration>/Managed/<Module>/`; generated native factory tables and the target bootstrap live under `<Configuration>/Native/<Module>/` and compile through the normal native graph. Authored files are linked relative to their owning module directory, so the default source folder appears as `Scripts/` (for example, `Scripts/Numerics/Vector3f.cs`) without a repository-wide path prefix. Custom ScriptsPath locations retain their module-relative folders. Generated sources are linked into the managed project without copying authored files. `ModuleIdentity.g.cs`, `CompilationDefaults.g.cs`, target `ApplicationEntry.g.cs`, per-header `Headers/<module-relative-path>.g.cs` and `BindingMappings.json` are the generator-owned inputs; HeaderTool also emits the supported LIBEFUNCTION wrappers into those same per-header files (see [bindings](Bindings.md#minimal-instance-method-bindings)).

Native and managed project pairs share the owner's solution folder. Managed pairs are excluded from default solution scheduling because the target-entry NMake action invokes BuildTool once for both graphs. Opening/building an individual generated C# project compiles its managed references with the normal SDK and does not invoke native builds. Generation requires no native compiler or child SDK invocation. BuildTool compiles managed assemblies directly with its embedded Roslyn API and the .NET 11 targeting pack, without dotnet build, MSBuild, restore or a generated csproj. Tool bootstrap remains based on authored tool projects; standalone SDK builds of editing projects still require an SDK. Shared generated defaults preserve C# 13, framework implicit usings, assembly attributes, nullable/unsafe support and effective optimization and DEBUG symbols across the two paths.

BuildTool schedules managed DLL tasks alongside shaders and native actions under the same job limit and `[N/M]` counter. Managed tasks become runnable when their managed providers finish; they do not wait for unrelated shaders, C++ compilation, archives or product linking. Native compilation retains the shader-header barrier through explicit pending-header dependencies. Roslyn reads/parses sources asynchronously with bounded parallelism and performs CPU-bound emit on a worker task so it cannot block scheduling other ready work.

Managed compilation consumes evaluated module sources, generated C# and explicit managed references directly. It does not inspect or generate csproj/solution files. The build generates only required binding inputs for the selected configuration/managed dependency closure; IDE generation remains an explicit `generate` operation. `Scripts/BuildEditor.ps1` also builds without implicitly regenerating projects; use the separate GenerateProjects script when editing inputs change.

The framework-dependent host root, configured DOTNET_ROOT roots, user-local installation and standard platform locations are searched for Microsoft.NETCore.App.Ref 11.0 reference assemblies. This also supports the self-contained WSL BuildTool published by the Windows helper script. Missing targeting packs produce a diagnostic; host runtime implementation DLLs are not used as a fallback. Framework reference bytes and both Roslyn/compiler implementation identities participate in the action cache, together with source membership/content, mapping inputs, managed dependencies, configuration and generated defaults. SDK environment or csproj contents do not determine the build.

Direct emit writes each assembly and portable PDB plus a deterministic deps.json for its transitive managed project dependencies. Assemblies live in `Artifacts/Bin/<Target>/<Platform>/<Architecture>/<Configuration>/Managed/`; state remains per-owner under the matching Obj partition. Debug/Release symbols include the fixed net11.0 framework symbols. No NuGet packages, arbitrary SDK targets, source generators or analyzers are consumed by this direct managed path yet. Failed/cancelled emits clear their output/cache state. Clean/rebuild includes both languages, and unchanged assemblies are skipped.

`BindingTypeMapping` is a public Rules record available equally to engine and game code. It describes native and managed types, managed provider module, native include, boundary types, BoundarySize in bytes, converters in both directions, `BindingOwnership`, `BindingValueForms`, optional cleanup functions, and module-relative `InputFiles` for converter/header dependencies. Mapping declarations are serialized deterministically into each module's `BindingMappings.json`, including hashes of declared input files. A provider adds a managed dependency unless it is the declaring module itself. Duplicate native spellings (ignoring whitespace and leading `::`), unknown providers, invalid flags/names and missing declared inputs fail generation with rule/module context. Aliased C++ spellings cannot yet be resolved semantically. NativeType, ManagedType, ProviderModule and NativeHeader may be declared without converters for type identity alone. Type-only mappings suppress duplicate class generation and resolve generated base classes. If any conversion fields/forms are supplied, all boundary types, directional converters and forms are required. Managed type existence is checked during provider compilation; value converter signatures and unmanaged boundary contracts are checked when compiling generated calls; see Bindings.md. An `IsObject = true` manual mapping participates in Object constructor inheritance and requires the protected native-type forwarding constructor; it is independent of value conversion fields. Parameterless Object construction is implemented; mapped value parameters/returns execute the declared authored converters; no SIMD/native layout reinterpretation is inferred.

For example, a user module that already has a native CoreObject dependency can declare a value mapping using the same public API as the engine:

```csharp
BindingMappings =
[
    new()
    {
        NativeType = "game::Score",
        ManagedType = "Game.Score",
        ProviderModule = "MyGame.Gameplay",
        NativeHeader = "ScoreBinding.h",
        NativeBoundaryType = "game::ScoreBoundary",
        ManagedBoundaryType = "Game.ScoreBoundary",
        NativeToBoundary = "game::ScoreBinding::ToBoundary",
        NativeFromBoundary = "game::ScoreBinding::FromBoundary",
        ManagedToBoundary = "Game.ScoreBinding.ToBoundary",
        ManagedFromBoundary = "Game.ScoreBinding.FromBoundary",
        Ownership = BindingOwnership.Value,
        Forms = BindingValueForms.Value | BindingValueForms.ReturnValue,
        InputFiles = ["Public/ScoreBinding.h", "Scripts/ScoreBinding.cs"],
    },
],
```

The example is a fragment of `ModuleDefinition` initialization; the named types/converters and input files must be authored by the owning project. Callable use additionally requires BoundarySize and compatible value ownership/forms; resource-owning mappings remain declarations. [The accepted plan](Bindings.md) separates this foundation from ObjectReferencer, hosting, exceptions and automatic member wrappers.


Stage 1 validation (2026-11-21): Windows and WSL Linux passed 59 focused generation/native-build regression cases, followed by all 14 managed-project cases including the additional separate-process no-op regression. Actual EditorEngine Debug target builds produced seven managed assemblies alongside the native product on both hosts; repeated builds completed with zero pending actions. The managed fixture also compiled Debug and Release and tested authored/generated source composition, mapping input invalidation, generated-source removal, managed consumer scheduling, failed output/cache invalidation and clean. Windows Visual Studio and Linux VS Code editing outputs were regenerated. macOS verification was unavailable because the remote SSH connection timed out. These checks do not establish runtime interop, GUI, mobile or performance support.


Direct managed compiler validation (2026-11-21): Windows and WSL Linux passed 74 focused generation, scheduling, shader and build tests (one macOS-only case skipped per host). The final 17-case managed suite verifies project-free builds from cleared fixture outputs, isolated DLL/dependency loading, Debug/Release symbols and defaults, unsafe/implicit usings, portable PDB source checksums with and without a UTF-8 BOM, cancellation/recovery, failures, membership invalidation and no-op builds across CLI processes. Actual EditorEngine Debug builds produced seven directly compiled managed assemblies on Windows and Linux; unchanged rebuilds had zero pending actions. The Windows helper's published self-contained WSL BuildTool also completed the full shader/native/managed build and a zero-action rebuild using installed targeting-pack discovery. macOS was unavailable due to SSH timeout. Windows Visual Studio and Linux VS Code projects were explicitly regenerated; no GUI validation or runtime bindings support is implied.

ScriptsPath validation (2026-11-21): Windows and WSL Linux each passed 54 managed-project/generation tests, including the Scripts default, missing default directory, Add/Clear selection, ignored unregistered locations and invalid explicit inputs. EditorEngine Debug builds and explicit Visual Studio/VS Code regeneration passed on both hosts. CoreObject authored metadata moved to Scripts/AssemblyInfo.cs. macOS was unavailable due to SSH timeout.

Generated Visual Studio solutions mark the selected target's native `startupModule` or, by default, its native entry module with `DefaultStartup="true"`. Script pairs remain excluded from default solution builds. Visual Studio uses this default when no per-user startup selection exists ([upstream behavior](https://github.com/microsoft/vs-solutionpersistence/issues/107)).

## Desktop managed entrypoint

Executable target JSON supports optional `"scriptEntryPoint": "libe.EditorStartup"`. The named public static type in the entry Script assembly supplies `public static void Start()`. A Script pair and libe.ManagedHost dependency are required; Launch exports the latter contract. Compilation checks the actual type/method. Pair eligibility still follows CoreObject dependencies automatically.

BuildTool generates the unmanaged managed-entry stub, emits the entry assembly's .NET 11 runtimeconfig alongside DLL/PDB/deps output and stages the installed target host pack's nethost library beside the executable. Stage is included in the shared task counter and summary and participates in content/output cache validation. No target build uses an SDK command or generated project. The application needs an installed .NET 11 runtime. See Bindings.md for initialization order, cleanup and current exception limits.

## Focused test execution

```powershell
dotnet test Source/Tools/BuildTool.Tests/BuildTool.Tests.csproj --filter FullyQualifiedName~NativeRuntimeTests
```

NativeRuntimeTests groups 14 CPU probes: String, Object lifetime, Actor/numerics, Camera,
Scene, Components, Tick, Movement, Input, Font, Widget, TextBlock, null rendering and glyph
curve packing. It copies engine inputs and evaluates rules once, then builds a common Debug
executable. Each probe runs in its own process. Debug runs one representative owner-thread
violation to verify the diagnostic. The native control block checks owner-thread access and
reference-counter underflow during normal Debug runs. The C++ files keep their standalone
main unless LIBE_TEST_SUITE is defined by the shared fixture.

To repeat the CPU suite in Release, set `LIBE_TEST_RELEASE_RUNTIME=1` before running the same
command. Filter on `FullyQualifiedName~NativeRuntimeTests.ReleaseRuntimeContracts` to run
only that configuration. The generated-object ABI tests still run in both configurations
by default.

Use focused suites for ordinary changes. Run GPU/window probes when implementation changes
affect those paths, and sanitizers when lifetime/memory changes justify them. Updating only
the test harness does not require a fresh editor GUI run. Default xUnit collection parallelism
is two; native compilation inside the shared fixture uses up to four compiler jobs.
