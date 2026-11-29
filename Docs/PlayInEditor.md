# Connect a game's native Play session

An external game's Editor module can register one native Play session factory
per editor executable. The factory runs on the editor thread after Play has
cloned the authored scene and before the execution scene's first Tick. It can
visit existing actors and create runtime actors in the supplied scene. Each
successful Play starts from a new clone. The editor owns the execution scene.
Stop and editor shutdown destroy the session while its scene is still alive,
then explicitly invalidate the scene and its actors. A failed clone or a
throwing factory leaves the editing scene in place.

For Chess, place the registration source in a Game-owned Editor module such as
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
