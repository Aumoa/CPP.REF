# Direct native builds

BuildTool evaluates authored module/target rules and directly executes C++ compilers, archivers, and linkers. IDE files and diagnostic plans are outputs, never inputs to native execution.

```text
Rules -> immutable evaluated project
          |-> Visual Studio Makefile projects / diagnostic plans
          +-> NativeBuilder -> Installation -> compiler / archiver / linker
                    |
                    +-> ActionCache + compiler-reported dependencies
```

## Commands and host selection

```sh
# From the owning project root; Linux commands run inside Linux/WSL.
dotnet run --project Source/Tools/BuildTool/BuildTool.csproj -- build --project . --target EditorEngine --configuration Debug
# For a published tool:
BuildTool build --project /path/to/libeEngine.libeproj --target EditorEngine --platform Linux --compiler clang --jobs 8
BuildTool build --project . --target EditorEngine --module libe.Core
BuildTool rebuild --project . --target EditorEngine --configuration Release
BuildTool clean --project . --target EditorEngine --configuration Debug
BuildTool package --project /path/to/Chess/Chess.libeproj --engine . --target ChessPlayer --configuration Release
```

Platform defaults to the host OS. Matching Windows/Linux x64 and macOS arm64 hosts and targets are implemented. Windows uses MSVC; Linux accepts default/clang/clang++ or gcc/g++. The Linux default is Clang. A native Linux build requires Clang/GCC, ar and the requested system libraries, plus the .NET 11 runtime for a framework-dependent tool. The Windows bootstrap script publishes BuildTool self-contained into Artifacts/Bin/Tools/BuildTool/Linux/x64/<Configuration>/ so WSL does not need a system-wide .NET installation.

`--module` selects a module in the chosen target graph and its dependency closure. It does not change the target context passed to rules. A full build selects the target entry and additional module closures. Clean and rebuild normally clear the target/platform/architecture/configuration output partition. For an independently linked Windows game DLL, `--module` limits the operation to game module inputs and intermediate outputs. Clean can remove outputs without discovering a compiler, but currently requires valid project definitions. Each configuration has independent outputs and action state. Changing the compiler invalidates actions in the same partition.

## Shared native game

[SharedScene](../Samples/SharedScene/Source/Runtime/Game/Private/Main.cpp) uses
one C++ game module and one player target on desktop, Android and iOS. Build from the
engine root on the corresponding host. For Linux or macOS use `Linux` or `MacOS`
in the first command. The mobile builds require the shader tools described below.

```sh
dotnet run --project Source/Tools/BuildTool -- build --project Samples/SharedScene --engine . --target SharedScene --platform Windows --configuration Development
dotnet run --project Source/Tools/BuildTool -- package --project Samples/SharedScene --engine . --target SharedScene --platform Android
dotnet run --project Source/Tools/BuildTool -- package --project Samples/SharedScene --engine . --target SharedScene --platform iOSSimulator
```

With one Android test device or a booted iOS simulator, use the corresponding pair of commands.

```sh
adb install -r Samples/SharedScene/Artifacts/Packages/SharedScene/Android/arm64/Development/SharedScene-development.apk
adb shell am start -n dev.libe.sharedscene/android.app.NativeActivity

xcrun simctl install booted Samples/SharedScene/Artifacts/Packages/SharedScene/iOSSimulator/arm64/Development/SharedScene.app
xcrun simctl launch booted dev.libe.sharedscene
```

Look for a rotating crystal and two smaller satellites against the sky. Tap or
left-click the center crystal to shrink and pause it. On mobile, go Home and
return to the same session. The crystal should still be paused in the same pose.
Tap again to restore animation and check both orientations. A new session starts
with a moving crystal. See [the player lifecycle](PlatformBootstrap.md#shared-player-session).

The [scene list](../Samples/SharedScene/ProjectSettings/BuildSettings.yaml) selects
[Orbit](../Samples/SharedScene/Assets/Orbit.libeasset) by GUID. Open it with the
game editor target so that the reflected `sample::Crystal` type is available.
On Windows, run these commands and open `Orbit.libeasset` from the Project tab.

```powershell
dotnet run --project Source/Tools/BuildTool -- build --project Samples/SharedScene --engine . --target SharedSceneEditor --platform Windows --configuration Development
& ./Samples/SharedScene/Artifacts/Bin/SharedSceneEditor/Windows/x64/Development/libe.EditorEngine/libe.EditorEngine.exe --project Samples/SharedScene/SharedScene.libeproj
```

Save the scene and rerun the player package command for each platform. The
same [cooker](Serialization.md#scene-assets-and-packages) follows asset references
and compiles scene and material data for all players. The sample uses one shared
mesh, an Amber material and the built-in Lit shader compiled for each backend.
An empty scene list still allows `Configure` to populate a fresh scene.

Declare module runtime files relative to the owning project's `Assets/` directory.
For example, `RuntimeAssets = ["Config/settings.txt"]` copies a loose file to
`Assets/Config/settings.txt` beside the desktop executable. Existing module-relative
entries still work when their prefix points directly to the owning `Assets/`.
New rules use Assets-relative paths. The file path inside `Assets/` must have no
parent components, filesystem links or nested projects.

Mobile Engine games can declare additional registered assets under `RuntimeAssets`.
Loose runtime files, managed startup and Script Actors are unsupported. MobileSmokeApp
omits Engine and has no game content. iOS device signing remains a separate step.

## iOS arm64

Use `--platform iOSSimulator` for the simulator and `--platform iOS` for the device SDK.
Both default to arm64. Each platform has separate plans, compile commands,
intermediates and binaries. Plan generation works without Xcode. Builds and VS Code
generation require an Apple silicon Mac with Xcode and the .NET 11 SDK.

To run [MobileSmoke](../Samples/MobileSmoke/MobileSmoke.libeproj), install an iOS Simulator
runtime in Xcode and use either command from the engine root.

```bash
# Build Development, run on a temporary iPhone 17 and remove the simulator.
bash Scripts/RunMobileSmokeIOS.sh

# Reuse an already running simulator without changing its boot state.
bash Scripts/RunMobileSmokeIOS.sh Debug booted
```

The second argument also accepts a booted simulator UDID from
`xcrun simctl list devices booted`. The script copies the binary to a private temporary
directory before `xcrun simctl spawn` because the loader can block on paths under
Documents over SSH. The console sample checks platform flags at compile time, then
runs Core string formatting and trimming. Expect `MobileSmoke passed` and exit code zero.

For direct builds, use these commands with .NET 11 on PATH.

```bash
game=(--project Samples/MobileSmoke --engine . --target MobileSmoke)
dotnet run --project Source/Tools/BuildTool -- generate "${game[@]}" --platform iOSSimulator --ide vscode
for platform in iOSSimulator iOS; do
    dotnet run --project Source/Tools/BuildTool -- build "${game[@]}" --platform "$platform"
    xcrun vtool -show-build "Samples/MobileSmoke/Artifacts/Bin/MobileSmoke/$platform/arm64/Development/MobileSmoke.Game/MobileSmoke.Game"
done
```

Apple Clang uses the SDK from `xcrun` and a minimum deployment target of iOS 17.0.
The Mach-O platform must be `IOSSIMULATOR` for `iphonesimulator` and `IOS` for
`iphoneos`. VS Code emits build tasks and compile commands without a host launch.
BuildTool supports native static libraries, console executables and UIKit apps
with Objective-C++, system frameworks and embedded graphics and compute shaders. Managed startup remains unsupported.

### iOS development app

`MobileSmokeApp` shares the Android sample's renderer and HLSL. Install the
[Metal shader tools](Graphics.md#metal-libraries) including DXC and SPIRV-Cross.
Package a Development `WindowedExecutable` game from the engine root.

```bash
# Build, install, launch, capture and remove a temporary iPhone 17 simulator.
bash Scripts/RunMobileSmokeIOS.sh --app

# Keep the app running on an existing booted simulator for interactive testing.
bash Scripts/RunMobileSmokeIOS.sh --app booted

# Package without launching. Use iOS for the unsigned device build.
dotnet run --project Source/Tools/BuildTool -- package --project Samples/MobileSmoke --engine . \
    --target MobileSmokeApp --platform iOSSimulator
```

The script also accepts the UDID of a booted simulator in place of `booted`. It
reinstalls and relaunches `dev.libe.mobilesmoke` on that simulator. Check
`Samples/MobileSmoke/Artifacts/Tests/MobileSmokeApp/iOSSimulator/{render.log,frame.png}`.
Expect a rotating cube with an RGB triangle on each face, on blue in portrait and orange in landscape.
Tap and drag in each orientation as in the [Android checks](#android-development-apk).
Switch apps and return, then terminate and reopen. Each return should resume
rotation at the current pixel dimensions.
See the [UIKit lifecycle](PlatformBootstrap.md#ios-window-scenes).

The package layout is
`Samples/MobileSmoke/Artifacts/Packages/MobileSmokeApp/<platform>/arm64/Development/MobileSmokeApp.app`.
BuildTool generates Info.plist and signs and verifies simulator bundles with an
ad hoc signature. Device bundles require separate Apple signing and provisioning
before installation. BuildTool does not produce an IPA.

## Android arm64

[MobileSmoke](../Samples/MobileSmoke/MobileSmoke.libeproj) is a small Game project
that links `libe.Core` and its fmt dependency. Its console entry checks platform
macros at compile time and exercises UTF-16 formatting and trimming at runtime.
Run these commands from the engine root with the .NET 11 SDK.

```powershell
$tool = "Source/Tools/BuildTool/BuildTool.csproj"
$game = @("--project", "Samples/MobileSmoke", "--engine", ".", "--target", "MobileSmoke")
dotnet run --project $tool -- generate @game --platform Android

# Example for a side-by-side installation of NDK r29
if (-not $env:NDK_HOME)
{
    $env:NDK_HOME = Join-Path $env:ANDROID_HOME "ndk/29.0.14206865"
}
dotnet run --project $tool -- build @game --platform Android --configuration Debug
```

Plan generation needs no NDK and writes all four configurations under
`Samples/MobileSmoke/Artifacts/Projects/MobileSmoke/Android/arm64/`.
Builds and `generate --ide vscode` use the NDK selected by `NDK_HOME`.
The VS Code workspace includes build tasks and a compilation database.
It omits local debug launches for Android binaries.

The first target uses API 26 and the arm64-v8a ABI. BuildTool invokes
[NDK Clang](https://developer.android.com/ndk/guides/other_build_systems)
with `--target=aarch64-linux-android26` for compilation and linking, uses
`llvm-ar` for static libraries and links libc++ statically into the executable.
Host tool discovery covers Windows/Linux x64 and macOS arm64. The reference
build uses Windows x64 and NDK r29. Use `--compiler default` or `--compiler clang`.

With adb on PATH, run the following on a connected arm64 Android device with API 26 or newer.

```powershell
$binary = "Samples/MobileSmoke/Artifacts/Bin/MobileSmoke/Android/arm64/Debug/MobileSmoke.Game/MobileSmoke.Game"
adb push $binary /data/local/tmp/MobileSmoke
adb shell chmod 755 /data/local/tmp/MobileSmoke
adb shell /data/local/tmp/MobileSmoke
```

Success prints `MobileSmoke passed` and exits with code 0. For a desktop check
use the same build command with `--platform Windows` and run
`Samples/MobileSmoke/Artifacts/Bin/MobileSmoke/Windows/x64/Debug/MobileSmoke.Game/MobileSmoke.Game.exe`.

### Android development APK

The same game has a second target, `MobileSmokeApp`. Select it explicitly since
the sample's default player is the console test. In addition to `NDK_HOME`,
set `ANDROID_HOME` to an SDK with Platform 36 and Build Tools 36.0.0 and
`JAVA_HOME` to a JDK containing `java` and `keytool`. Install Platform Tools
for device checks and a SPIR-V capable [DXC](Graphics.md#shader-build) for the
embedded vertex and pixel shaders. Run from the engine root.

```powershell
dotnet run --project Source/Tools/BuildTool -- package --project Samples/MobileSmoke --engine . --target MobileSmokeApp --platform Android
$apk = "Samples/MobileSmoke/Artifacts/Packages/MobileSmokeApp/Android/arm64/Development/MobileSmokeApp-development.apk"
$adb = Join-Path $env:ANDROID_HOME "platform-tools/adb"
& $adb install -r $apk
& $adb shell am start -W -n dev.libe.mobilesmoke/android.app.NativeActivity
& $adb logcat -d -s MobileSmoke:I libe:I AndroidRuntime:E
```

Use a device or emulator listing `arm64-v8a` in `adb shell getprop ro.product.cpu.abilist`
with Vulkan 1.1 or newer and an sRGB window format. `MobileSmoke passed` reports
the Core check only. Look for `Vulkan adapter` and `Redraw` under the `libe` tag,
then verify the displayed pixels. The [native activity](PlatformBootstrap.md#android-native-activity)
draws a rotating cube every display tick. The clear color is blue in portrait (approximately
`#2199D3`) and orange in landscape (`#CB6135`). Rotation may recreate the activity.

1. Tap to reposition the cube. Hold to pause rotation and drag to move it.
   A second finger should not take over the drag. Release to resume rotation
   at the final position. Near the edges the cube shrinks to half size.
2. Rotate the device and verify the color and logged drawable dimensions change.
   Repeat the drag. The cube should keep its proportions. Each visible face
   should show one RGB triangle, with no rear faces showing through.
3. Press Home. Check for `Pause` and no more redraws. Bring the app back from
   Recents and check for `Resume`, a fresh redraw and continued rotation.
4. Press Back. Verify the launcher or previous app is visible and the window
   is released. Launch again to check that a new surface can present.

Capture a frame with `adb exec-out screencap -p > frame.png` in a shell with
binary-safe redirection. Sample inside the content area, away from system bars.
Emulator SwiftShader results cover software Vulkan only.

On Android, `build` for a `WindowedExecutable` produces `libmain.so` in the entry
module's binary directory. The native entry must export `ANativeActivity_onCreate`.
`package` selects Development by default and accepts only this configuration for
Android. It generates a [NativeActivity](https://developer.android.com/ndk/samples/sample_na)
manifest with the app ID `dev.libe.<lowercase project name>`, min SDK 26 and target
SDK 36. It checks the entry symbol, embeds the uncompressed library, runs
[zipalign](https://developer.android.com/tools/zipalign) with 16 KiB page alignment,
then signs and verifies the APK with [apksigner](https://developer.android.com/tools/apksigner).
Each package request assembles a fresh APK and reuses current native outputs.

The game keeps a local test key in `Artifacts/Android/debug.keystore` across
clean builds. Removing it changes the signing identity on the next package.
These debuggable APKs are for local testing only. Release signing, AABs and
managed startup remain unsupported. See [SharedScene](#shared-native-game) for game assets.

## Standalone game packages

On desktop, `package` incrementally builds the whole standalone game target and collects
its runtime files in `Artifacts/Packages/<Target>/<Platform>/<Architecture>/<Configuration>/`
under the game project. Release is the default for this command. Development is
also supported. Copy that folder as a unit and run the executable under the
entry module directory. Platform libraries such as the Windows MSVC runtime
remain machine prerequisites.

The package contains the executable, declared module runtime files, and scenes
registered in Build Settings. It follows serialized mesh, material and shader
references, preserves required asset metadata, and includes the corresponding
compiled shader binaries. Dependencies used only through game code must be
declared as module runtime files. For a target with a script entry point it also
contains the entry assembly, its transitive managed references, the entry
runtime configuration and dependency manifest, and the host library. The
target machine still needs the matching .NET runtime for such a game. Each
successful package replaces the previous generated folder for that partition.

Use `--output <directory>` to publish directly into a new or empty folder.
When `--target` is omitted, BuildTool uses the Game manifest's optional
`playerTarget`, a matching `<GameName>Player` target, or the only executable
target other than a server if there is just one. Select a [server target](BuildTool.md#build-a-dedicated-server)
explicitly with `--target`. The server uses the same ordered scene list and
keeps mesh, skeleton and animation references. Server content staging skips
Material, Shader and ColorTexture assets, including explicit runtime declarations
for those assets. Scene loading reads the same scene format and leaves mesh
materials unset. Server scripts must avoid loading graphics assets.

Run the [relocated server package test](Networking.md#relocated-server-package)
to verify the managed host, cooked content and network lifecycle together.

### Release server symbols

On Windows and Linux, `package` automatically archives symbols for a Release
Server under the game project's
`Artifacts/Symbols/<Target>/<Platform>/<Architecture>/Release/<id>/`.
The command prints the archive path on success. Record it with the deployed
version and keep the archive private alongside a copy of the matching package.
`--output` changes only the package location. Use a directory outside the
symbol archive. Ordinary builds, Development packages and player packages keep
their existing layout and debug information.

* Windows stores the linker PDB under the entry module directory in the archive.
* Linux requires GNU `objcopy` on the build host. It extracts the executable's
  debug information to `<EntryModule>/<EntryModule>.debug` and adds a
  `.gnu_debuglink` to the packaged executable. The executable in `Artifacts/Bin`
  retains full debug information. For local analysis, place the matching
  `.debug` file beside a copy of the packaged executable before starting GDB.
* Both platforms archive portable PDBs under `Managed/` for the assemblies
  included by a script entry point.

The ID is the SHA-256 of `manifest.json` in the archive. Its `Package` and
`Symbols` maps give SHA-256 hashes by relative path within each tree,
excluding the manifest itself. They cover the final cooked files and
executable. An identical package and symbol set reuse the verified archive.
If extraction or verification fails, the previous package stays in place.
Restore or move aside a damaged archive before retrying. BuildTool retains
older archives across builds and cleans. Manage their retention with the
corresponding deployments.

### Build configurations

| Configuration | Engine and ThirdParty | Game | Engine checks |
| --- | --- | --- | --- |
| Debug | Unoptimized | Unoptimized | On |
| DebugGame | Optimized | Unoptimized | On |
| Development (default) | Optimized | Optimized | On |
| Release | Optimized | Optimized | Off |

DebugGame keeps one release CRT and standard-library ABI for the entire target. MSVC uses `/MD` for every DebugGame module, with `/Od` for game modules and `/O2` elsewhere. Debug uses `/MDd` and `/Od`. Development, Release and DebugGame define `NDEBUG` for native standard-library and third-party assertions. Engine diagnostics are controlled by `DO_CHECK`. Native debug symbols and managed portable PDBs remain available in all configurations.

`BuildContext.Configuration` is the effective configuration for the module. In DebugGame, it is Debug for game-owned modules and Development for engine and third-party modules. `BuildContext.TargetConfiguration` is the requested configuration, used in output paths. Native and managed compilers and shader generation use the effective settings. Managed `DEBUG` is defined for modules built with Debug semantics.

## Installations

Installation owns discovery, compiler identity, environment, command construction, output naming, system link inputs, and compiler dependency parsing. NativeBuilder owns scheduling, outputs and cache decisions. Extending a platform should not put compiler switches into rule evaluation or the process scheduler.

- VisualStudioInstallation uses vswhere (including prerelease installations) and the selected installation's default MSVC toolset. It requires MSVC 14.50+ and discovers the newest complete x64 Windows SDK through the registered SDK root. It directly invokes cl.exe, lib.exe and link.exe, with toolset/SDK include and library directories. It uses fixed C++23 mode: /std:c++23 on 14.52+, /std:c++23preview on older supported toolsets. Windows definitions include UNICODE/_UNICODE; Debug uses /MDd /Od, Release /MD /O2. /Z7 embeds object debug data without a shared compiler PDB, and the final linker writes a PDB.
- UnixInstallation shares Linux driver, depfile and ar conventions. GccInstallation and LinuxClangInstallation identify concrete compiler families. Discovery verifies the target triple and asks the driver for system includes and subordinate tools. The compiler driver performs final linking so its runtime/startup objects are selected correctly. Debug uses -O0, Release -O2, with -std=c++23 and debug information. X11 is a normal -lX11 dependency.

Commands use argument lists and response files, without shell concatenation. A controlled inherited environment supplies process essentials, locale/time and PATH; Installation adds its explicit toolchain environment. Ambient CL/INCLUDE/LIB/CPATH-style overrides are not inherited. The effective environment participates in the action signature. Errors include tool diagnostics and a nonzero CLI result. Ctrl+C cancels rules and execution, terminates running compiler process trees, and returns 130.

## Execution and outputs

BuildTool plans all work across the selected target's dependency closure as one build, rather than building each module as a separate request. Incremental checks finish before execution, so the denominator counts only pending compiler, archiver and linker tasks. A pending producer also schedules its downstream archive/link tasks, even if the producer later emits identical bytes. Header-only and already-current actions do not consume task numbers.

Tasks report in completion order with one shared counter; parallel diagnostics stay with their task. Static archive creation uses the same `Link` label as executable linking. Each duration measures the compiler/archiver/linker invocation, while the final one-line summary includes native planning, toolchain discovery and execution time. A no-op build reports zero tasks and the total elapsed time.

```text
Building libe.EditorEngine (Windows/x64/Debug): 12 tasks.
[1/12] Compile Object.cpp (0.08s)
...
[8/12] Link libe.Core.lib (0.02s)
...
[12/12] Link libe.EditorEngine.exe (0.16s)
Build complete: 7 compiled, 4 archived, 1 linked in 2.41s.
```

Shaders, native compilation, direct Roslyn managed compilation, archive creation and product linking share one dependency scheduler and parallelism limit (`--jobs`, default host processor count). Native compilation waits for pending shader headers, while independent managed projects can start immediately and consumers start as soon as their managed references finish. Each archive becomes ready when its own pending object producers finish; it does not wait for unrelated compilation or dependency archives. Cached inputs need no scheduled producer. Newly unblocked outputs take priority over compilations that have not started yet. The product link waits for its own objects and all required pending archive producers. After an action fails, independent actions continue and actions that depend on the failed output are skipped. BuildTool reports every action failure and includes failed and skipped counts in the summary. The progress counter advances for executed actions only, so it can end below the planned total. Packaging requires a successful build. Header-only modules have no compiler/archive action. Dependency libraries are separate static archives; static-library targets do not merge their dependency archives into a single distributable library.

Object names combine source basename and a project-relative path hash to avoid collisions. Objects, response files, dependency reports and state live under Artifacts/Obj/<Target>/<Platform>/<Architecture>/<Configuration>/. Binaries live under the corresponding Artifacts/Bin partition. Each full-target build writes compile_commands.json under Artifacts/Projects/<Target>/<Platform>/<Architecture>/<Configuration>/ using the actual compile arguments and host paths. VS Code generation can emit the same database before compilation. A module-only build leaves it intact instead of replacing it with a partial graph. Database arguments also make SDK/include environment overrides explicit for editor processes. C++ IntelliSense uses the same evaluated include/definition exports as compilation.

Visual Studio owns logs and tracking files beneath Artifacts/Obj/VisualStudio/<Target>/<Platform>/x64/<Configuration>/<Module>/. Its generated IntDir must remain outside the native clean partition because Visual Studio may keep its project log open while invoking BuildTool clean/rebuild. Target cleanup removes the corresponding Obj/Bin partition, including managed products, and preserves this IDE state.

### Native game DLLs for a Windows editor target

A Windows game editor target can opt one native runtime module into
independent DLL builds. List its ID in `additionalModules` and set
`nativeGameModule` to the same ID. For example, add these properties to
a game editor target:

```json
{
  "additionalModules": ["MyGame.Native"],
  "nativeGameModule": "MyGame.Native"
}
```

The selected module uses engine dependencies. Set `GenerateReflection = true`
in its module rule to include native reflection in the DLL. Its generated
reflection catalog is scoped to the loaded DLL version. For the reloadable
editor target, put C# scripts and managed bindings in other modules. The DLL
uses the same target configuration, toolchain and C++ runtime as the editor.
Use a full editor build after changing the host ABI, toolchain or build rules
that affect the host. A full build records the compiler, module compile
settings, host headers (including generated reflection), executable and
import library. A module-only build rejects a missing or mismatched stamp
before linking. Close the editor, build the full target and reopen it after
such a change. This intentionally also catches header edits that happen to
leave the ABI unchanged.

For a module whose only C# file is a standalone player startup, the rule
can exclude that script from the Windows editor configuration. Keep the
same module ID so existing scene references continue to resolve. For
example, in the module's `Evaluate` method:

```csharp
var reloadable = context.Platform == "Windows" && context.Target == "MyGameEditor";
if (reloadable)
{
    ScriptsPath.Clear();
}

return new ModuleDefinition
{
    Id = "MyGame.Native",
    Role = ModuleRole.Runtime,
    GenerateReflection = true,
    PublicIncludePaths = ["Public"],
    PrivateIncludePaths = ["Private"],
    TestPaths = ["Tests"],
    PrivateDependencies = reloadable ? ["libe.Engine"] : ["libe.Engine", "libe.Launch"],
    ManagedReferences = reloadable ? [] : ["libe.Engine"],
};
```

This example assumes a Windows editor and a standalone player. Keep any
scripts needed during editing in a separate managed module. A target with
`nativeGameModule` is Windows-only. Use a separate target for other platforms.

Build the whole target to create the editor and its import library. Subsequent
source edits to the native game module can use the module build while the editor
is running:

```powershell
dotnet run --project Source/Tools/BuildTool/BuildTool.csproj -- build --project <game> --engine . --target <editor> --platform Windows --configuration Development --module MyGame.Native
```

BuildTool publishes successful links under
`Artifacts/Bin/<Target>/Windows/x64/<Configuration>/NativeGame/<Module>/`.
`current.txt` gives the relative path to the latest DLL. Each version has a
distinct directory with a DLL, PDB, and the host executable's SHA-256 digest.
Failed compiles and links preserve the previous published version. An
up-to-date build reuses the existing publication. After publishing, BuildTool
keeps the new and immediately preceding versions and attempts to remove older
build outputs. Locked DLLs retain their symbols and host stamp for a later
cleanup pass. Cleaning the module preserves published versions. A full
editor target clean removes them.

#### Refresh the running editor

In a Windows game editor with `libe.EditorStartup`, stop Play, save the changed
C++ files and press **Ctrl+R**. File → Refresh Assets and the Project browser's
Refresh button use the same operation. The editor runs BuildTool in the
background for its own project, target, configuration and `nativeGameModule`.
It checks incremental build inputs on every request. A current DLL remains
published without a new link. Keep the original BuildTool output available.
Diagnostics go to `Artifacts/Editor/Refresh.log` in the game project.

On success the editor stages the latest DLL, reconstructs the edit scene and
updates the Outliner creation menu, Add Component and Properties. Reflected
Actor and Component fields migrate by name. New fields keep constructor
defaults. Use [FormerlySerializedAs](Serialization.md#reflected-fields) to
read a renamed field's previous key. Scene references become invalid
after replacement. Stop Play before refreshing and wait for completion before
starting Play again. See [asset refresh](AssetEditing.md#refresh) for draft,
scene and undo behavior.

The DLL links to the editor's import library and shares its C++ runtime,
reflection types and object ownership. Native game exports include Actor and
Component, Scene queries and asset loading, GameViewport input and HUD
attachment, CameraComponent, static and skeletal mesh components, StaticMesh,
HeightField, Asset, Material, Shader, and the Slate widget bases, Overlay,
Border, VerticalBox, ColorBlock, TextBlock and FontFace. The DLL can use
`PlatformProcess::GetExecutablePath()` to locate resources staged beside the
editor. The host retains archive members that provide APIs used only by the DLL.
A native game DLL can compare a clip's `AnimationClip::GetSkeletonGuid()` with
`SkeletalMesh::GetSkeleton().GetGuid()` and sample a compatible clip using
`AnimationClip::SampleLocalPose(skeleton, timeSeconds)`. Consume the borrowed
pose on the owner thread before requesting another sample from that clip.

#### Publishing a runtime API to a game DLL

Include `"NativeGameApi.h"` and mark the class definition with the owning
module's uppercase name plus `_API`. For example, the game can use
`clip.GetDuration()`, `clip.IsLooping()` and `clip.GetName()` through the
single `class ASSETS_API AnimationClip` declaration. Adding an out-of-line
method to this class requires rebuilding the host before reloading the game.

```cpp
LIBE_BEGIN_HOST_API
class ENGINE_API Example final
{
public:
    void Start();
    void Stop();
};
LIBE_END_HOST_API
```

Keep the diagnostic guards outside any `LIBECLASS()` annotation. The host
and game share the same toolchain, target, ABI settings and dynamic CRT.
The guards scope MSVC's class-layout warnings to that contract. They do
not establish compatibility between different engine builds.

- Replace `LIBE_GAME_API` on methods with one module annotation on the class.
  Use the module annotation separately on free functions and nested classes
  called from public templates. The old name remains a compatibility alias.
- Leave implementation types, header-only values and templates unmarked.
  Export the out-of-line helpers that templates call. Class export can
  instantiate implicit special members, including container assignments.
  Keep non-assignable schema builders header-only.
- For a new module, add the empty consumer fallback in
  [NativeGameApi.h](../Source/Runtime/Core/Public/NativeGameApi.h) and set
  `PrivateDefinitions = ["EXAMPLE_API=LIBE_HOST_API"]` in the module compiling
  the definitions. For header-only Platform, WindowsPlatform owns the code.
  Use `LinkWholeArchive = context.NativeGameModule is not null` for archives
  providing otherwise unreferenced API implementations. Preserve existing
  whole-archive requirements.

The Windows reloadable editor links these static libraries into the host
executable. Only the defining module emits `dllexport`. Game calls resolve
through the host import library. Prefer functions for shared state since
this arrangement does not import data variables. Ordinary static builds
expand the annotations to nothing. Game-only refresh keeps the engine loaded.

Use `MakeShared` for widgets and pass them to the viewport or parent as
`SharedRef<Widget>`. These containers own their children. Keep game-side
observations as `WeakPtr`, release input registrations in EndPlay, and let
Play teardown destroy the viewport tree. Take care with type-erased callbacks
or standard-library holders created by game code. Unregister and release them
from host-owned or external services before the DLL retires. The Object
lifetime pin covers a live object's most-derived destructor.

Engine code, embedded ray shaders, player and dedicated server binaries require
their normal builds. Refresh retains the host CLR and runs only in Edit mode.

### Reload a C# game module in the editor

Add a C# runtime module to the desktop game editor target. Put its source in the
module's `Scripts/` directory and declare `libe.Engine` in `PublicDependencies`
and `ManagedReferences`. The module can reference the engine's managed APIs.
Keep native sources, reflection and manual binding mappings in other modules.
Only the configured C# module gets a fresh context for each Play.

```json
{
  "schemaVersion": 1,
  "name": "MyEditor",
  "outputKind": "WindowedExecutable",
  "entryModule": "libe.EditorEngine",
  "scriptEntryPoint": "libe.EditorStartup",
  "additionalModules": ["MyGame.Scripts"],
  "managedGameModule": "MyGame.Scripts"
}
```

If the same editor uses `nativeGameModule`, keep it in a separate module in
`additionalModules`. Include `MyGame.Scripts` in the player target as well and
use the normal player scene factory registration there. A scene references a
public Actor with a parameterless constructor as `MyGame.Player, MyGame.Scripts`.
The editor's generated wrappers, other game assemblies and editor extensions
(including custom Inspectors and property drawers) stay in the host context.
Place editor extensions in a separate module, with references to host types.

Open the game manifest from its own built editor and press **Ctrl+R** in Edit
mode. BuildTool compiles the configured module and the editor validates the new
assembly while the previous edit scene stays available. Refresh then restores
the scene using existing serialization, including unsaved transforms and
supported `[Property]` values. New fields retain their initializers. Use stable
CLR type and serialized field names. A missing scene type or a restore error
rejects the candidate. The current scene and last accepted script version
remain available for Play even if the file on disk has changed. Read compiler
diagnostics in `Artifacts/Editor/Refresh.log` and load or restore failures in
the editor Console. Stop Play before applying code changes.

The engine creates a new scene and collectible script context from the accepted
assembly on each Play. Stop calls `EndPlay`, clears the execution scene and
input, and requests unloading of that context. Static fields in the configured
module start fresh on the next Play. A subscription to a host service, a timer,
or a pending task can keep the old context alive. Dispose those registrations
and cancel or drain work in `EndPlay`. Keep background jobs away from the
owner-thread-only binding APIs, and defer native resource cleanup to that thread.

```csharp
public sealed class Player : Actor
{
    private CancellationTokenSource? m_play;

    public override void BeginPlay()
    {
        m_play = new CancellationTokenSource();
        // Pass m_play.Token to work owned by this Play session.
    }

    public override void EndPlay()
    {
        m_play?.Cancel();
        m_play?.Dispose();
        m_play = null;
        // Dispose registrations with host input or timer services here.
    }
}
```

#### Play with the native game module

Use the ordinary `LIBECLASS()` Actor definition, a parameterless constructor
and `LIBEPROPERTY()` fields for authored settings. BuildTool generates the
DLL entry point. In the editor, open the Outliner context menu and select the
qualified Actor type. Edit its fields in Properties and save the scene as
usual. Include the same native module in the player target to load the scene
there.

Play constructs reflected Actors and value Components from the selected
DLL version and restores their named fields before `BeginPlay()`. Stop
destroys the Play scene and discards its runtime mutations. An independent
module build also takes effect on the next Play. Use Refresh to update
the edit scene and its authoring menus after such a build.

The editor checks the host executable digest and the entry ABI before using
the publication. With a last-good Play version, it falls back if the new DLL
fails to load or reconstruct the scene. If the new version fails during
`BeginPlay()`, it stops that Play and retries with the last-good version on
the next Play. Live game objects keep their DLL mapped through completion
of their C++ destructors, including destruction deferred by an active borrow.

Non-reflected modules can still export `LibeGetNativeGameModuleApi` and submit
detached Actors through `NativeGameContext` using the earlier Play callback
path.

#### Retiring a native game DLL

Use object destruction and EndPlay for per-object subscriptions and Play
session work. For resources shared by a whole version, a game DLL can export
an optional cleanup function. For example, a module with its own callback
registry and worker pool can use the following pattern.

```cpp
#if PLATFORM_WINDOWS && LIBE_EDITOR
extern "C" __declspec(dllexport) void LibeBeforeNativeGameUnload() noexcept
{
    UnsubscribeGameCallbacks();
    StopAndJoinGameWorkers();
}
#endif
```

The two calls are game-provided operations. The editor invokes the hook on
its owner thread when the last editor owner releases a reflected version,
before releasing the library handle. This includes rejected migration
candidates, which may never have played. The previous successful Play version
can remain loaded for fallback. A refresh with no new version does not retire
the current DLL.

Stop accepting new callbacks, unsubscribe and drain outstanding work before
returning. Do not throw, reenter the editor or wait for work that needs its
owner thread. An existing object borrow can delay its destructor and actual
DLL unmapping beyond this call. Keep destructor dependencies alive until
the object releases them. The hook cannot discover external registrations
or guarantee cleanup on abrupt process termination.

#### Runtime lifetime probe

A Windows x64 Development probe confirmed that a game DLL can share the
editor's engine runtime and unload after the destruction of a native Actor.
The probe relinked the built editor into an isolated directory, exported the
engine symbols needed by the test Actor, and linked two versions of a game DLL
against the editor's import library. The PE import table identified the editor
as the provider of the Actor and ObjectReferencer symbols. Both sides observed
the same `Actor::StaticType()` address. This kept a single copy of the runtime
in the editor executable.

After normal engine initialization and editor configuration, the probe created
a game-defined Actor with `MakeShared` inside the DLL and attached it to a
native Scene from the editor side. The editor called the DLL's `Tick` override
and requested destruction through the Scene while holding an active borrow.
Strong and weak handles stopped resolving immediately. The game destructor ran
exactly once when the borrow ended. The Windows loader confirmed the DLL was
unmapped after releasing `PlatformLibrary`, and the expired weak handle could
then be released safely. The second DLL was compiled and linked while that same
editor process was running, and passed the same checks with a different
`Tick` result.

The probe exercised a game subclass with inherited Actor metadata. Registering
and replacing game-owned reflected types, and retiring callbacks or tasks
before unloading their DLL, require separate validation.

The Windows Development editor's normal F5 Play and Stop path was also
verified with an external game fixture. A DLL built during Play first ran
after Stop and the next Play. The test observed each Actor's lifecycle and
checked the process module list after replacement. It also verified fallback
after a factory exception, fallback on the Play after a BeginPlay exception,
and rejection of a DLL published with a different host fingerprint.

BuildTool serializes build/rebuild/clean requests sharing an output partition through a cancellable cross-process file lock. Other configurations and targets use distinct outputs. Windows solution builds enable only the selected entry native project by default; other native projects remain individually buildable. Native projects do not emit ProjectReference items: Visual Studio can schedule those dependencies despite BuildReference=false. IntelliSense consumes the already evaluated include/definition settings directly. The target entry project's commands request the whole target; explicitly building a different module project passes --module and builds that module's closure in one BuildTool invocation. MSBuild may build authored C# tools and dispatch NMake actions; it never schedules native source compilation. No CMake/Make/Ninja executor is involved.

Executable products link all selected archives and system libraries. Linux groups archives to resolve static dependency ordering. LinkWholeArchive applies full inclusion only to flagged libraries: /WHOLEARCHIVE on Windows, scoped --whole-archive/--no-whole-archive on Linux. Launch retains its native entry functions while standard CRT startup remains intact.

## Incremental state

MSVC /sourceDependencies JSON and GCC/Clang -MD depfiles report the files used by preprocessing, including system headers. BuildTool does not attempt to parse C++ include syntax or infer conditional compilation independently.

An action is current only when its command/environment/toolchain signature matches, required input membership remains valid, and SHA-256 hashes of its recorded inputs and outputs match. This detects changed content even when size and modification time are preserved, as well as deleted headers, missing/corrupt objects, changed flags, tool replacements and missing binaries. Compiler binaries and discovered supporting tools are hashed. Link inputs include explicit archives and discovered CRT/system libraries; arbitrary linker scripts and transitive loader dependencies are not a fully hermetic toolchain snapshot yet.

Native and managed compilation use separate cache versions (`NativeCompilerCacheVersion` in `NativeBuilder` and `ManagedCompilerCacheVersion` in `ManagedBuilder`). Rebuilding the BuildTool assembly for a change such as progress logging leaves cached products current. Bump the corresponding version when a BuildTool change requires recompilation and is not already represented by the action signature or tracked inputs. Generated inputs, native tool binaries, Roslyn assemblies and .NET targeting-pack references still invalidate the applicable actions when they change.

Include-search file membership is fingerprinted conservatively across selected include directories, source directories, the Source tree and system includes. Adding/removing files can invalidate more compilations than strictly needed, avoiding stale results when a newly added header shadows a previously resolved one. Known dependency content changes only invalidate consumers. This favors correctness over minimum invalidation; directory scanning and repeated content hashing can be optimized later. Symlinked include trees and toolchain updates should be followed by rebuild until their complete search/loader state is modeled.

Action state is deleted before execution and published atomically only after successful output/dependency hashing. Failed or cancelled actions cannot make partial output current. A successful independent action may still be reused after another action fails. Archives are recreated from the current object list, so removed source members cannot survive an ar update. Missing/corrupt cache state triggers work instead of being authoritative.

Source/rule/toolchain changes during a running build are currently unsupported; finish editing before starting the build. There is no PCH, unity build, C++ language module/header-unit scheduler, general HeaderTool/generated-header task graph, shared-library pipeline, remote cache/execution or installer creation. MSVC dependency reports containing module/header-unit imports are explicitly rejected. Apple Clang compiles Objective-C++ and links declared SDK frameworks. Apple builds emit Mach-O binaries. The iOS package step also creates an app bundle. See [iOS arm64](#ios-arm64) for simulator execution.

## Validation

C# NativeActionSchedulerTests use deterministic task gates to verify archive/compilation overlap, cached inputs, output priority, final-link dependencies, the shared job limit, independent work after failures and cancellation without relying on compiler timing.

C# NativeBuildTests use the installed host toolchain to build and run a small Debug executable in a path containing spaces and Korean characters. They check no-op builds, same-timestamp header changes, private flags, object collisions/corruption, failure recovery, removed archive members, missing outputs, corrupt state, module builds, concurrent requests, process cancellation and clean/rebuild. Generation/Roslyn tests remain separate from GUI checks. Scripts/BuildEditor.ps1 -SmokeTest validates the actual Windows/Linux editor window through EditorSmokeTest.

Dependency format references: [MSVC /sourceDependencies](https://learn.microsoft.com/en-us/cpp/build/reference/sourcedependencies), [GCC preprocessor dependency options](https://gcc.gnu.org/onlinedocs/gcc/Preprocessor-Options.html).

## Native language and external warnings

Native source discovery includes .c as well as C++ extensions. Explicit SourceFiles lists allow importing upstream source membership without scanning entire directories. C inputs use C17; project C++ stays C++23. DisabledWarnings applies only to the owning compilation and is never inherited by consumers. See [CMakeImport.md](CMakeImport.md) for the shared native model and static CMake source-list importer; CMake/Make/Ninja are still not build executors.
