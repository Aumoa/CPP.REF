# libeEngine Project Instructions

## Project Context

- libeEngine is a new C++ engine project that uses `C:\Workspace\CPP.REF` as a reference.
- Reference code should be adapted to the conventions below when introduced into this project.

## Design for Reuse

- Before implementing a feature, consider the current requirement and plausible follow-up use cases. Review existing APIs and contracts, and keep caller-specific policy outside shared engine behavior so later callers can reuse the implementation.
- Implement the scope needed today and check what the next use case would require from existing callers, public APIs, and persisted data. Weigh the cost of those changes against the complexity of providing an extension point now.
- When designing a feature or evaluating a request, review how Unity and Unreal Engine commonly solve the same problem, including which responsibilities belong to engine APIs, application code, and assets. Adopt patterns that fit libeEngine's existing contracts and the intended usage.

## Work Tracking

- Track engine work in the Kaneo `libegames` workspace, in the `libeEngine` project (`LIB`). Search for an existing issue before starting work and create one if needed. Record scope, acceptance criteria, status, decisions, verification, and the resulting commits in the issue.
- Give new issues descriptive titles. Kaneo assigns each issue its key. Use that key verbatim in references and handoffs.
- Assign new issues to the current Kaneo MCP user by default. Resolve the account with `whoami` and pass its ID as `userId` to `create_task`. Follow explicit requests for a different assignee or an unassigned issue.
- Use To Do, In Progress, In Review, and Done. Mark blocked issues with the `Blocked` label, record what will unblock them, and add a Blocks relation when the prerequisite has its own issue. Remove the label when the issue can resume.
- Use parent tasks and subtasks for work with a shared deliverable. Apply the `Epic` label to a parent when the work spans several independently deliverable tasks. Use a sprint label such as `Sprint 2026-12-14` only for work selected for that iteration.
- For requests from downstream projects, record the use case, proposed public API, constraints, and acceptance criteria in the engine issue. Link any downstream integration issue and record the supported API, validation, commit or version, and adoption notes for the requester. Track downstream implementation in its owning project.
- When evaluating a feature request, record the relevant Unity and Unreal Engine examples and what existing libeEngine APIs and asset workflows already support. Use that comparison to decide whether shared engine support is needed, and record the reasoning and scope in the issue.

## Commit Messages

- Use `#LIB-123: Handle resize after device recovery` with the Kaneo-assigned issue number and a concise English imperative summary.
- When a commit addresses several issues, write the LIB prefix once and separate the numbers with commas and no spaces, as in `#LIB-123,124: Handle resize and device recovery`. Include only issues addressed by the commit.

## Domain-Specific Instructions

- Apply this file repository-wide. Before editing a module or tool, look for `AGENTS.md` in its directory and along the path to the files being changed. Apply the relevant instructions even when the client does not load nested files automatically. For cross-module changes, read the local instructions for each affected module, including owners of contracts the change relies on.
- Add an `AGENTS.md` next to the module's `*.Module.cs` or in a tool's root when it has lasting, actionable rules of its own. Use it for module-specific invariants, ownership boundaries and focused validation. Link to existing contracts for detail. Keep repo-wide conventions here and shared interface contracts in the domain guides below. Avoid duplicating rules or adding placeholder instruction files.

Before changing behavior, dependencies, tests, generators, or documentation in a domain below, read its linked contract. Read every applicable guide for cross-module work, since directory boundaries alone do not determine applicability.

- [Build and project contracts](Docs/AgentGuides/Build.md): BuildTool, module and target rules, ThirdParty, generated IDE projects, native build execution, and external game integration.
- [Runtime contracts](Docs/AgentGuides/Runtime.md): Numerics, Actor, Scene, Components, Camera, and RenderView, including callers that depend on their lifetime or math behavior.
- [Platform, graphics and Slate contracts](Docs/AgentGuides/Graphics.md): platform backends, Launch, Engine lifecycle, RHI, shaders, renderers, window/GUI validation, and Slate.
- [Reflection contracts](Docs/AgentGuides/Reflection.md): HeaderTool, reflected headers and generated code, Type, Assembly, and CoreObject metadata.

When source files are added, removed, renamed, or moved, or another change affects generated project contents, regenerate the affected editing solution and projects with BuildTool. Report any failure or environment limitation.

## Repository Structure and Build Policy

- The repository root is the engine root. Use `Source/` directly; do not add an `Engine/Source/` wrapper.
- `Source/Runtime/<Module>/` contains C++ runtime modules. Put public files in `Public/`, implementation files and internal headers in `Private/`, and focused module tests in `Tests/`. Each module explicitly sets `PublicIncludePaths`, `PrivateIncludePaths`, and `TestPaths`; these lists have no implicit defaults. Do not add a `libe/<Module>/` wrapper beneath `Public/`; include files relative to the module public include root, such as `"Object.h"`. Organize subsystem subdirectories only as needed.
- `Source/Tools/<Tool>/` contains development tools, including BuildTool and the future HeaderTool. Tools may use C# or C++. Put C# tool test projects in sibling `Source/Tools/<Tool>.Tests/` directories.
- `Source/Editor/` is reserved for editor source. Do not create placeholder projects or empty directories before they are needed.
- `ThirdParty/` holds external dependency definitions, patches, licenses, and deliberately vendored source. Download caches and compiled dependencies belong under `Artifacts/`.
- `Build/` holds authored build definitions and toolchain configuration; it is not an output directory.
- `ProjectSettings/` holds shared, source-controlled project settings such as the build scene list.
- `Scripts/` holds user-facing convenience scripts, including tool bootstrap, build, run, and validation entry points.
- `Targets/` holds authored `*.Target.json` product definitions discovered by BuildTool.
- `Assets/` holds engine-owned shaders and resources; `Samples/` holds games using the same project format and build path as external games.
- `Tests/` holds integration tests spanning modules. `Docs/` holds architecture and workflow documentation.
- `Artifacts/` holds generated code, IDE project files, intermediate files, binaries, and packages, and must be excluded from Git. Generated solution and VS Code workspace files are the location exception: keep them in the owning project root for convenience, while still excluding them from Git. Use `Generated/Bindings/`, `Projects/`, `Obj/`, `Bin/`, and `Packages/` beneath it as needed.

### Authored Files and Generated Files

- Among project and solution files, only authored C# `.csproj` files for tools and their test projects under `Source/Tools/` are tracked in Git. Tool build configuration such as `Directory.Build.props` may also be tracked.
- Never commit `.code-workspace`, `.sln`, `.slnx`, `.slnf`, `.vcxproj`, `.vcxproj.filters`, other generated IDE project files, or generated bindings project files.
- C++ source, headers, build definitions, binding metadata, generator source, and generator templates are authored inputs and are tracked.
- Project-owned generated C++ headers always use the `.generated.h` suffix, including embedded compiled shaders.
- All bindings are generated by BuildTool or HeaderTool and are not tracked. Do not create a manually maintained `Source/Bindings/` tree.
- Generate bindings beneath the owning engine or game's `Artifacts/Generated/Bindings/`, separating `Native/` and `Managed/` when applicable. Any bindings `.csproj` is generated there too; a bindings project file is not required.
- Build definitions are the source of truth for project composition. BuildTool generates IDE projects and owns native build orchestration.
- Bootstrap tools directly from their tracked `.csproj` files without requiring a solution or generated bindings.

## C++ Baseline and Managed Object Root

- Use ISO C++23 for project-owned native code targeting Windows, Android, macOS, Linux, and iOS. Select the corresponding compiler mode explicitly; do not use a moving latest-standard mode.
- Keep shared runtime code portable. Check C++23 library feature availability against each target toolchain before use; selecting C++23 does not by itself establish platform support.
- `libe::Object` is the native root of engine-managed classes. Consult the [object lifetime contract](Docs/ObjectLifetime.md) and the [CoreObject instructions](Source/Runtime/CoreObject/AGENTS.md) when changing Object or the native ownership mechanism.
- Create project-owned C++ Object-derived instances with `MakeShared<T>` and express nonempty creation/insertion results with `libe::SharedRef<T>`. Use `libe::SharedPtr<T>` when ownership may be empty, resettable, or a query may fail; `MakeShared<T>` itself returns `SharedRef<T>` and is defined in `"SharedRef.h"`. Use `WeakPtr<T>` for retained non-owning relationships; raw pointers/references are borrowed views only. Do not add direct `new`/`delete`, `std::unique_ptr`, `std::shared_ptr`, or by-value Object ownership to project code. Explicit legacy-lifetime tests may still exercise stack/unique-owned objects; do not adopt these into a reference group. Non-Object RAII resources, opaque implementation state, numerics and standard shared immutable data keep their appropriate native ownership types. The temporary unique_ptr inside MakeShared is construction-failure protection, not a second public ownership path.

- Use `nullptr` to explicitly express an empty `SharedPtr<T>` or `WeakPtr<T>` in C++. Prefer `return nullptr;` and direct initialization, assignment or arguments when the destination type is known. Use `SharedPtr<T>(nullptr)` or `WeakPtr<T>(nullptr)` when the expression needs a specific type for deduction or overload resolution.

## Strings

- Use `libe::String` from `"String_.h"` as the default owning immutable engine string. Its storage is UTF-16 `char16_t` code units, with ordinal comparisons and explicit lengths; preserve embedded nulls and unpaired surrogates. Borrowed views and platform/encoding boundaries require explicit lifetime and conversion handling. Do not replace established APIs mechanically; see `Docs/String.md`.

## Automated Test Selection

- Add a permanent automated test only when it protects an identifiable behavior or contract and the expected regression-detection benefit clearly outweighs the recurring build, execution, and maintenance cost. Prioritize failures that are easy to introduce and hard to notice during routine use. Serious consequences can also justify coverage for a less likely regression.
- Start with existing coverage. Prefer strengthening an existing test with a representative case when it can expose the same failure.
- Choose the smallest reliable verification for the risk. Use a Debug `check` for an internal invariant exercised by normal use and focused manual verification for straightforward, readily visible behavior. When permanent coverage is valuable, prefer a focused test and reuse its existing build, fixture, or offscreen harness where practical. Use a real window when the contract requires native input or presentation.
- Create temporary feature-specific tests as needed during development. When the feature is complete, remove temporary tests and any fixtures used only by them if the tests fall below the permanent coverage threshold above. Retain tests that meet it.
- Apply the same standard when expanding a suite. Consolidate or remove overlapping cases when they catch the same failure. Keep coverage for distinct, costly regressions in areas such as lifetime, ABI boundaries, and error recovery.
- Choose validation for the current change. Skip tests that open real windows by default, even for editor or rendering changes, and use focused offscreen or headless coverage when it verifies the affected behavior. Run the smallest real-window test only when the change warrants checking native input, window management, swapchain presentation, or another behavior that requires the OS window. Run window tests when the user explicitly requests them. Keep automated real-window tests opt-in and identify any window behavior left unverified when it matters to the change.

## Tool Tests

- Write C# tool tests in C# using xUnit and the Visual Studio test adapter. Use `ProjectReference` to the tool under test; do not add Python test runners for .NET tools.
- Track test `.csproj` files under `Source/Tools/`; discovery automatically includes them under `Tools` in generated solutions.
- Keep BuildTool independently bootstrappable: production tools must not depend on test projects or test packages. Solution builds compile tests; execute tests explicitly with `dotnet test <test-project.csproj>` or Visual Studio Test Explorer.
- Keep test binaries, intermediates, temporary fixtures, and test results under `Artifacts/`. Isolate fixtures and validate their paths before recursive cleanup.

## Validation and Runtime Cost

- Do not add runtime checks merely to defend against clear violations of an explicit API precondition or internal invariant. Use check for useful invariant diagnostics without side effects. Debug, DebugGame and Development enable check, while Release omits it.
- Validate likely accidental misuse when API behavior, documentation or ownership rules leave room for misunderstanding. Weigh the likelihood of the mistake, its consequences, check frequency and cost: use minimal validation for unlikely mistakes, and favor useful checks for reasonably likely mistakes. Clarify the contract where possible rather than accumulating defensive checks.
- Distinguish build configurations deliberately. Debug may run more extensive diagnostics; Development and Release retain checks needed for likely mistakes and required behavior without unnecessary performance cost. Do not assume that a useful Debug diagnostic must also run in optimized builds.
- Preserve checks that implement supported behavior or handle normal runtime state, such as object invalidation, repeated destruction/disposal, session shutdown and supported concurrency. These are not redundant misuse checks. Avoid repeating validation once an internal call path has already established the same precondition and it cannot change before use.

## Code Formatting and Readability

- Include project-owned headers with double quotes (`"..."`) and external headers, including standard library, OS SDK and third-party headers, with angle brackets (`<...>`). Project-owned includes cover all engine and game modules regardless of the including module, as well as generated project headers. Apply this to generated C++ and code examples too.

- Apply these rules to project-owned C++ and C# code, including module rules, code templates, and documentation examples. Preserve third-party formatting; use the native block syntax in languages such as Python.
- For C++ string formatting, use `fmt::format` or `std::format` instead of stream-based formatting. Choose an available API appropriate for the character type and target toolchain.
- Always write `virtual` on C++ virtual member function declarations, including overriding functions and virtual destructors. Keep `override` and/or `final` as applicable; these do not replace the explicit `virtual` keyword. For example, use `virtual void OnDestroy() noexcept final;` and `virtual ~Actor() noexcept override;`. This applies to declarations inside the class; do not repeat `virtual` on out-of-class definitions.
- Always use braces for control-flow bodies, including `if`, `else`, `for`, `foreach`, `while`, and `do`, even when the body contains only one statement. Never omit an outer loop's braces around a nested loop.
- Put opening and closing braces on separate lines (Allman style). Never place a braced body's contents on the same line as either brace, including short or empty bodies, type declarations, enums, lambdas, and object initializers.
- Initialize values at declaration whenever their inputs are already available. Prefer constructors, C++ aggregate/designated initializers, and C# object initializers over default construction followed by immediate member assignments. Keep C++ designators in member declaration order and group nested values in nested initializers. Separate assignments are appropriate for API output parameters, dependent computations, resource acquisition/lifetime requirements, and later state changes; do not add helper machinery solely to force these into an initializer. Preserve zero/default values and use `const` when the initialized value does not change.
- Separate logical steps with blank lines: validation, data preparation, iteration, output, and return. Keep closely related statements together; do not insert blank lines mechanically between every statement.
- Wrap long conditions, argument lists, and expression chains at meaningful boundaries with consistent indentation. Prefer one statement per line and readable intermediate values over densely packed code.
- Keep the C# formatting settings in `.editorconfig` aligned with these rules. Format existing code when changing it and keep generated C# test fixtures consistent too.

## C# Namespace Conventions

- Use PascalCase for C# namespaces, with `libe` as the engine namespace exception. Preserve the exact lowercase `libe` spelling; this exception does not make other namespace names lowercase.
- Generated Script compilation defaults provide `global using Object = global::libe.Object;` so unqualified `Object` resolves to the engine root rather than `System.Object`. Share this default between direct compilation and generated editing projects; tool projects retain their own namespace and using conventions.

## C++ Naming Conventions

Use the following conventions consistently in project-owned C++ code. Preserve external API names and third-party code conventions.

| Category | Convention | Examples |
| --- | --- | --- |
| Namespaces | Lowercase; nest by subsystem as needed | `libe`, `libe::render` |
| Classes and structs | PascalCase; no category or engine prefixes | `RenderDevice`, `Vector3` |
| Enums | PascalCase; use scoped `enum class` | `TextureFormat` |
| Enumerators | PascalCase | `TextureFormat::Rgba8Unorm` |
| Type aliases and concepts | PascalCase | `EntityId`, `Serializable` |
| Functions and methods | PascalCase | `CreateTexture()`, `GetPosition()` |
| Local variables and parameters | camelCase | `frameIndex`, `deltaTime` |
| Public data members and properties | PascalCase; no member prefix | `Position`, `Imaginary`, `W`, `Width` |
| Non-public non-static data members | `m_` followed by camelCase | `m_frameIndex`, `m_width` |
| Non-public static data members | `s_` followed by camelCase, except named constants | `s_instanceCount` |
| Named constants | `k` followed by PascalCase | `kMaxFramesInFlight` |
| Macros | `LIBE_` followed by UPPER_SNAKE_CASE | `LIBE_ASSERT`, `LIBE_EDITOR` |
| Module exports | Uppercase module name followed by `_API` | `CORE_API`, `ASSETS_API`, `ENGINE_API` |
| Template type parameters | Meaningful PascalCase names; `T` for simple cases | `Element`, `Allocator`, `T` |
| Headers and sources | Match the primary type name; use `.h` and `.cpp` | `RenderDevice.h`, `RenderDevice.cpp` |

### Additional Naming Rules

- Write identifiers in English.
- Use affirmative, question-like boolean names: `IsVisible()`, `HasParent()`, `CanRender()`, and `m_isEnabled`. Do not use a boolean type prefix such as `bVisible`.
- Treat acronyms as words: `GpuBuffer`, `DxcCompiler`, `entityId`, and `LoadPng()`. Preserve spelling required by external APIs.
- Include units when otherwise ambiguous: `timeoutMs`, `sizeBytes`, and `angleRadians`. Units may be omitted when the type clearly expresses them, such as `std::chrono::milliseconds`.
- Express roles through meaningful names such as `TextureHandle`, `RenderDeviceDesc`, and `ShaderCompiler`. Do not add category prefixes such as `C` for classes or `F` for structs.
- Keep conventional names required for standard-library interoperability, such as `begin()`, `end()`, and `value_type`.
- Do not introduce identifiers with a leading underscore or a double underscore.
- Prefer typed constants over macros for constant values. Constant naming takes precedence over member prefixes: use `kMaxFramesInFlight` for a static constexpr constant.
- Public fields use the same PascalCase convention as properties, including fields in structs and internal state structs. If the natural field name would collide with a class or struct type name, append a single trailing underscore, for example, `SharedRef<Shader> Shader_;`. This exception applies only to data members. Use a role-specific name when the role itself is distinct. Named constants keep the `kPascalCase` rule regardless of accessibility.
- Unlike CPP.REF's `m_Compiler` spelling, use `m_compiler` for non-public fields here. The variable name following a member prefix is always camelCase.

### Example

```cpp
namespace libe::render
{
    enum class TextureFormat
    {
        Rgba8Unorm,
        Rgba16Float,
    };

    struct TextureDesc
    {
        uint32_t Width = 1;
        uint32_t Height = 1;
        TextureFormat Format = TextureFormat::Rgba8Unorm;
    };

    class RenderDevice
    {
    public:
        static constexpr uint32_t kMaxFramesInFlight = 3;

        bool IsInitialized() const noexcept;
        void BeginFrame(uint32_t frameIndex);
        TextureHandle CreateTexture(const TextureDesc& desc);

    private:
        uint32_t m_frameIndex = 0;
        bool m_isInitialized = false;
    };
}
```

## Build and diagnostic macros

- For [runtime APIs published to native games](Docs/NativeBuild.md#publishing-a-runtime-api-to-a-game-dll), put the owning module's export macro on the class definition by default. Annotate free functions separately. Keep templates, header-only types and implementation details unmarked.
- Include "PlatformDefines.h" for PLATFORM_WINDOWS, PLATFORM_LINUX, PLATFORM_MACOS, PLATFORM_ANDROID and PLATFORM_IOS; each is always 0 or 1. Include "BuildConfig.h" for LIBE_BUILD_DEBUG, LIBE_BUILD_DEBUG_GAME, LIBE_BUILD_DEVELOPMENT, LIBE_BUILD_RELEASE, LIBE_EDITOR and DO_CHECK. Use #if or if constexpr for boolean flags, not defined/ifdef.
- Keep compiler/SDK detection in portability adapters. Compiler attributes, intrinsic feature detection, SDK-required macros and generated identifiers may still use compiler facilities when necessary.
- Use check for invariants without side effects: disabled check does not evaluate its expression. ensure always evaluates once and returns bool; enabled diagnostics report failures once per call site, without terminating. Debug, DebugGame and Development set DO_CHECK to 1. Release sets it to 0. Neither replaces required validation or supported error handling. BuildTool sets configuration flags and target-wide LIBE_EDITOR from the selected module graph.

- See [native macro contracts](Docs/Macros.md) for configuration defaults, include boundaries and diagnostic semantics.
