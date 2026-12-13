# Native build and diagnostic macros

BuildTool force-includes "CoreBuild.h" for Core and native modules that depend on it
directly or transitively. Third-party modules are excluded. MSVC uses /FI and Clang/GCC
use -include. Visual Studio IntelliSense and the compilation database use the same
header. It provides platform and build configuration definitions and, in C++,
the engine diagnostic macros.

Engine exports `LIBE_WITH_ENGINE=1` to modules that consume it. The default is 0.
Mobile Launch uses this definition to select the player session or the low-level RHI probe.

It also provides `TEXT("literal")` through the lightweight `"TextMacros.h"`.
Include `"String_.h"` before using the macro; the forced include does not pull
String or fmt into every translation unit. TEXT produces an owning UTF-16
String with the literal's explicit length. It is an exception to the usual
LIBE-prefixed macro naming convention.

Windows SDK include boundaries save the engine TEXT, undefine it so the SDK can
define its own version, and restore the engine version after all related SDK
headers. Use explicit wide Win32 APIs and `L"..."` for native arguments:

```cpp
#pragma push_macro("TEXT")
#undef TEXT
#include <Windows.h>
#include <Shellapi.h>
#pragma pop_macro("TEXT")
```

Apply the same boundary when another external SDK defines TEXT. Do not use the
engine TEXT to supply a Windows `wchar_t*` argument.

"PlatformDefines.h" provides PLATFORM_WINDOWS, PLATFORM_LINUX, PLATFORM_MACOS,
PLATFORM_ANDROID and PLATFORM_IOS. Exactly one is 1 on supported targets and the others
are 0. Apple SDK target detection distinguishes iOS from macOS; Android is not Linux.
These values support both #if and C++ if constexpr. Compiler/SDK detection stays in this
adapter; compiler attributes and SIMD feature detection remain in their portability code.

"BuildConfig.h" provides LIBE_BUILD_DEBUG, LIBE_BUILD_DEVELOPMENT, LIBE_BUILD_RELEASE,
LIBE_BUILD_DEBUG_GAME, LIBE_EDITOR, LIBE_SERVER and DO_CHECK. DEBUG, DEVELOPMENT and RELEASE describe
the effective module configuration. DEBUG_GAME describes the whole target and can coexist
with DEBUG on game modules or DEVELOPMENT on engine and third-party modules.
BuildTool supplies configuration flags and target-wide LIBE_EDITOR=1 when the selected
module graph contains an Editor module, including when building one module of that target.
LIBE_SERVER is 1 for Server targets and defaults to 0. The corresponding C#
symbol is defined only for Server targets.
BuildTool also defines LIBE_WITH_TOON_RENDERING as 0 or 1 from the target's module graph
for both native and shader compilation. Standalone header users default to 0.
Native compilation and IDE definitions share ModuleSettings. NDEBUG/_DEBUG remain compiler
arguments for CRT and third-party compatibility. Standalone header users have a centralized
NDEBUG fallback. LIBE_EDITOR defaults to 0. DO_CHECK defaults to the effective Debug or
Development setting. Configuration decisions should use
these engine flags rather than testing the standard/CRT flags throughout engine code.

Use check(expression) and ensure(expression) directly in C++ modules covered by
the forced include. Standalone C++ consumers can include "AssertionMacros.h".

- Enabled check evaluates its expression once. A false result reports expression, source
  file and line to stderr, flushes it and aborts. It never throws across a native boundary.
- Disabled check does not evaluate its expression. Never put required side effects in it.
- ensure always evaluates its expression once and returns its bool result. When DO_CHECK
  is enabled, false results report once per call site using an atomic flag. It does not
  terminate. With diagnostics disabled, it only evaluates and returns the expression.
- Debug, DebugGame and Development enable DO_CHECK. Release disables it. Normal invalidation, disposal and other
  supported runtime error handling must remain ordinary code, independent of this flag.

Game code formats text through String::Format in "String_.h". Core owns the fmt
integration and saves, undefines and restores check/ensure around the external headers.
Other engine integrations should expose engine APIs and apply the same scoped treatment
at their external include boundary when these macro names collide.

Reflection bodies use GENERATED_BODY(), first in a marked class before access labels by
convention. Other reflection markers retain LIBECLASS, LIBEPROPERTY and LIBEFUNCTION.
HeaderTool and its fixtures use the same spelling; the previous body marker is not aliased.

Validation: the shared String CPU probe checks platform/configuration booleans and the
single-evaluation/disabled-check behavior in Debug and Release. Its ordinary test assertions
stay active in Release and do not depend on DO_CHECK. HeaderTool tests cover the renamed
body marker and generated metadata.
