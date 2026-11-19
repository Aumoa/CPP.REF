# Static CMake source-list import

ThirdPartyRules.FromCMake reads one explicitly named, self-contained source-list variable from an authored CMakeLists.txt. It does not configure or build with CMake. BuildTool remains the compiler/archive/link executor and uses the same scheduling and incremental cache as engine modules. The initial scope is deliberately source-list extraction, not complete target reconstruction.

```csharp
public override ThirdPartyDefinition EvaluateThirdParty(BuildContext context)
{
    var imported = FromCMake(context, "ThirdParty.Example", "1.0", "LIB_SOURCES");

    return imported with
    {
        PublicIncludePaths = ["include"],
        PrivateDefinitions = ["EXAMPLE_STATIC"],
        DisabledWarnings = context.Platform == "Windows" ? ["4267"] : [],
    };
}
```

The returned immutable record contains Id, Version, explicit SourceFiles and the input CMake file as a solution item. SourceDirectories remains empty. Include paths, definitions, dependencies, feature settings and licenses are authored overrides; they are not inferred from target_include_directories or configure-time probes. The caller can replace/filter/extend SourceFiles and any other native setting with a record `with` expression. The original record is unchanged. The optional `variables` argument supplies explicit CMake variable values (semicolon-separated lists); `file` selects a module-relative input file. Output paths are normalized relative to the rule directory. Final evaluated source paths must exist, stay inside the owning project, and use a supported native source extension.

## Supported subset and diagnostics

- Command parentheses, quoted arguments, common escapes, line comments and bracket comments/arguments are recognized. Selected bracket/escaped values requiring literal dollar or semicolon semantics are rejected rather than expanded incorrectly.
- Read set/unset/option and list APPEND, PREPEND, REMOVE_ITEM and REMOVE_DUPLICATES for the selected variable and its explicit variable dependencies. `${NAME}` expansion and ordinary semicolon lists are supported. set CACHE uses the authored default; this is not a persistent CMake cache. Explicit import inputs take precedence. PARENT_SCOPE is rejected.
- Resolve source-affecting if/elseif/else/endif branches using target Windows/Linux flags and the requested Debug/Release configuration, not host OS. Boolean conditions, NOT, parentheses, STREQUAL, integer EQUAL, and equal-precedence left-to-right AND/OR are supported. Unknown condition variables require explicit overrides instead of guessing. This is a strict subset, not full CMake policy or quoted-variable semantics.
- Diagnostics identify the input file and line for unsupported selected producers, unresolved variables, generator/environment/cache expressions, malformed syntax and source mutations in functions/macros/loops. GLOB and custom generation are not executed.

Only the selected list's direct statements and references inside the chosen file are interpreted. Unrelated CMake commands are ignored: include/add_subdirectory are not followed, functions/macros are not called, target_sources and target properties are not reconstructed, and no processes, file writes, downloads, configure_file, SDK probes or build-system generators run. A variable whose final contents depend on another file, implicit macro mutation or target-level additions is outside this contract even if a partial list is visible in this file. Select a self-contained list, supply explicit inputs/overrides, or extend the reader with tested support; do not treat import success as equivalence to a full CMake configure. Source membership is reevaluated on every BuildTool request, so changes to the list affect normal native planning without caching a stale imported rule.

## Shared native rules and third-party identity

ModuleDefinition and ThirdPartyDefinition share NativeDefinition for source membership, include paths, definitions, dependencies, system libraries, warning exclusions and solution display fields. There is one evaluated native build graph and one compiler path. ThirdPartyRules already derives from ModuleRules; it is a policy adapter, not a separate build engine. Keeping it is useful for required pinned versions, ThirdParty IDs, browsing/license policy and avoiding engine reflection/bindings settings on external libraries. This distinction is not required merely to compile source files. The definition split now adds policy without duplicating native compile settings.

SourceDirectories recursively discovers .c, .cpp, .cc and .cxx. SourceFiles adds an exact list without recursively including neighboring source files. The union is deduplicated and sorted. .c compiles as C17 (/TC /std:c17 or -x c -std=c17); C++ continues to use C++23. Linux uses the selected GCC/Clang driver with an explicit language. Compiler-reported includes, command flags and tool identities still drive incremental invalidation; GCC's C cc1 executable is tracked alongside cc1plus.

DisabledWarnings belongs only to the compiled module/dependency itself, never to consumers. Windows identifiers are numeric warning codes mapped to /wd; Linux identifiers are warning names without the -W prefix, mapped to -Wno-. Invalid identifiers are rejected. Normal warning levels stay enabled. Changing exclusions changes the compiler command and invalidates affected compilation cache entries.

## FreeType adaptation

FreeType's original pinned CMakeLists.txt supplies BASE_SRCS. The local rule filters out Windows resources (resource compilation is not implemented) and replaces platform ftsystem/ftdebug paths with upstream portable src/base implementations to avoid configure-time platform-header probes. It retains the authored outline-driver module/options headers and explicit include/definition settings. Source selection now follows the upstream list (42 C translation units); only the chosen module classes are registered. No C++ wrapper source files remain.

MSVC exclusions 4244 and 4267 cover upstream narrowing conversions; 4065 covers an empty switch under the reduced module configuration. These are FreeType-local. Linux needs no exclusions for this configuration. The copied CMakeLists.txt remains unmodified upstream source at the revision recorded in UPSTREAM.txt. Enabling additional drivers or optional libraries still requires reviewing module registration and feature configuration explicitly.

C# CMakeImportTests cover parsing, branch selection, variable/list operations, immutable overrides, unsupported syntax diagnostics, no command execution, actual mixed C/C++ compilation, local warning flags and no-op native rebuilds. The real FreeType integration is additionally checked through FontFaceTests and the Windows/WSL editor glyph smoke probes.

References: [CMake condition semantics](https://cmake.org/cmake/help/latest/command/if.html), [CMake language](https://cmake.org/cmake/help/latest/manual/cmake-language.7.html).
