# Play in Editor

## Scene-authored C# controllers

Add an optional script identity to an actor record in a version 1 scene:

```yaml
    script: "Chess.ChessController, Chess.Game"
```

The identity names a public C# subclass of `libe.Actor` with a public parameterless
constructor, in a Script assembly included in the target. The editor restores it
when opening the scene. If the identity cannot be resolved, loading fails before
replacing the current scene. The native binding still identifies the mapped base
type. The scene file preserves the authored script identity and the existing
actor fields and supported native components. It does not serialize C# fields.

Play constructs a new controller from the saved type and copies the authored
actor fields and components. Constructors run before attachment. After the full
clone is ready, active actors receive `BeginPlay()` with a live owning scene and
its asset registry. Actors that were started and remain live receive `EndPlay()`
in reverse order on Stop, before the clone is destroyed. Actors added during
Play can tick normally and do not participate in this initial lifecycle pass.

An exception from the simulation tick or Game View input stops the Play session,
logs the failure, and restores the editing scene. The toolbar reports the stop,
and Play can start a fresh session afterward.

For a left-button press in the active Game View, `OnPointerPressed()` receives
the near and far world-space points from the view that drew the frame. A game
can call `Scene.PickMesh()` to get the closest active mesh Actor on that segment
and decide how to use the result. Edit-mode and Scene View clicks stay in the
editor. `Scene.LoadMesh()` and `Scene.LoadMaterial()` resolve GUIDs using the
asset registry attached to the execution scene. C# APIs use `string`. Generated
bindings pin UTF-16 inputs for the synchronous call and copy callback inputs
into owning managed strings.

In C++, poll `GameViewport::IsKeyDown(Key)` from Tick for a held logical key.
For example, check each side of a modifier independently.

```cpp
const auto viewport = GetGameViewport();
const bool shift = viewport && (viewport->IsKeyDown(libe::Key::LeftShift) ||
    viewport->IsKeyDown(libe::Key::RightShift));
```

`IsLetterKeyDown('W')` remains available in C++ and C# for uppercase ASCII
letters. Both queries read gameplay input after UI routing. In PIE, starting
Play or clicking inside Game View gives it keyboard focus. Clicking outside
or losing window focus releases its keys. Editor commands such as F5 and
shortcut chords retain their existing routing. In the player the viewport
uses the standalone window's routed keyboard state.

For example, Chess includes the controller in its runtime Script assembly.
The scene record is the gameplay entry. The editor starts its standard Script
entrypoint, and the game requires no Editor module or static registration.

Standalone players use the same actor factory. A player target that loads
scenes containing C# actors declares its own `scriptEntryPoint`. Its
`public static void Start()` calls
`new SceneActorFactory().RegisterForPlayerStartup();` before Launch loads
the first build scene. Launch runs `BeginPlay()` after loading and configuring
the scene and `EndPlay()` before shutting down the managed session. Left clicks
in the standalone camera view use the same world-space callback as PIE.
For assets referenced by a scene, assign a reflected asset field in Properties
and save the scene. For dynamic content outside the scene dependency graph,
set `playerTarget` in the game manifest and open **Build Settings → Additional Assets**.
Select an asset in Project and use **Add Selected Asset**. The list applies to
that player target across platforms; other CLI targets can declare their own
entries in `ProjectSettings/BuildSettings.yaml` under `additionalAssets`. Each
entry includes the asset and its dependencies in the package. Runtime code
still chooses when to load it. Use the scene list to include scenes.

```yaml
version: 2
scenes: []
additionalAssets:
  ExamplePlayer:
    - $asset:
        type: Material
        guid: 285194fa-79c2-4ab3-a9c8-d73ed403b4fe
```

Loose runtime files use the module's `RuntimeAssets` paths relative to its
owning project's `Assets/` directory.

## Native Play session factory

An external game's Editor module can register one native Play session factory
per editor executable. The factory runs on the editor thread after Play has
cloned the authored scene and before the execution scene's first Tick. It can
visit existing actors and create runtime actors in the supplied scene. Each
successful Play starts from a new clone. The editor owns the execution scene.
Stop and editor shutdown destroy the session while its scene is still alive,
then explicitly invalidate the scene and its actors. A failed clone or a
throwing factory leaves the editing scene in place.

For a native game, place the registration source in a Game-owned Editor module such as
`Chess.Editor`. Set these fields in its module rules alongside the usual source
and include paths:

```csharp
Id = "Chess.Editor",
Role = ModuleRole.Editor,
PrivateDependencies = ["libe.EditorEngine", "Chess.Game"],
LinkWholeArchive = true,
```

Add `Chess.Editor` to the Chess target's `additionalModules`. Keep
`entryModule` set to `libe.EditorEngine`, `startupModule` set to `Chess.Game`,
and `scriptEntryPoint` set to `libe.EditorStartup`. The whole-archive setting
keeps the registration translation unit in the binary even if nothing directly
references a symbol from it. Registration runs at program startup and only
records the factory. Allocate per-run game state inside the factory.

```cpp
#include "PlaySession.h"

#include "CameraComponent.h"
#include "Scene.h"

namespace
{
    class ChessPlaySession final : public libe::PlaySession
    {
    public:
        explicit ChessPlaySession(libe::Scene& scene)
            : m_scene(scene)
        {
        }

        virtual void OnGameViewPointer(const libe::PlatformEvent& event,
            const libe::GameViewPointerContext& context) override
        {
            if (const auto* button = std::get_if<libe::MouseButtonEvent>(&event);
                button && button->IsDown && button->Button == libe::MouseButton::Left)
            {
                HandleBoardClick(m_scene, context.X, context.Y, context.View);
            }
        }

    private:
        static void HandleBoardClick(libe::Scene& scene, uint32_t x, uint32_t y,
            const libe::RenderView& view);

        libe::Scene& m_scene;
    };

    const bool kRegistered = []
    {
        libe::RegisterPlaySession([](libe::Scene& scene) -> std::unique_ptr<libe::PlaySession>
        {
            return std::make_unique<ChessPlaySession>(scene);
        });
        return true;
    }();
}
```

Implement `HandleBoardClick` in the game. Use the dimensions from
`view.GetViewport()` with the view-local `x` and `y` to convert the click to
clip coordinates. The view supplies the camera matrices and position. The
callback also receives a const shared camera handle through `context.Camera`.

The pointer callback receives move, button and wheel events inside the active
Game View content during Play. `X` and `Y` are backing pixels measured from its
top-left corner. The original platform event retains its window-relative
coordinates when present. Wheel events use the most recent pointer position.
The engine uses the camera and view from the last prepared Game View frame.
It waits for a fresh view after a geometry or tab change and skips input when
no live camera is available. The editor handles Scene View and editing
interactions itself. Game pointer routing ends at the Game View bounds.
Callback arguments are borrowed for the duration of the call.
