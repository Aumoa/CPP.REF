#pragma once

#include "PlatformEvent.h"
#include "SharedPtr.h"
#include <cstdint>
#include <memory>

namespace libe
{
    class CameraComponent;
    class RenderView;
    class Scene;

    struct GameViewPointerContext
    {
        // Backing pixels from the top-left of the Game View content.
        uint32_t X;
        uint32_t Y;
        const SharedPtr<const CameraComponent>& Camera;
        const RenderView& View;
    };

    class PlaySession
    {
    public:
        // Runs on the editor thread with the execution scene still available.
        virtual ~PlaySession() noexcept = default;

        // Receives MouseMoveEvent, MouseButtonEvent and MouseWheelEvent.
        // Use context.X/Y for view-local coordinates. The arguments are borrowed.
        virtual void OnGameViewPointer(const PlatformEvent& event, const GameViewPointerContext& context);
    };

    using PlaySessionFactory = std::unique_ptr<PlaySession>(*)(Scene& scene);

    // Declare one static registration in a game Editor module linked with LinkWholeArchive.
    // The factory runs on each successful clone, before the first simulation tick.
    void RegisterPlaySession(PlaySessionFactory factory) noexcept;
}
