#pragma once

#include "InputRouter.h"
#include "PlatformApplication.h"
#include "RenderView.h"
#include "SharedPtr.h"
#include "SlateDrawData.h"
#include <exception>
#include <optional>
#include <span>

namespace libe
{
    class Actor;
    class Scene;

    struct OverlayView
    {
        RenderView View;
        bool ShowsGroundGrid = false;
        bool ShowsSelectionOutline = false;
        // Defaults to this view's position in the window's view list.
        std::optional<uint8_t> ExposureSlot = std::nullopt;
        // A frame shares captured material values (and deformed ray geometry) across its views.
        std::optional<float> AnimationPreviewSeconds = std::nullopt;
        bool SnapExposure = false;
    };

    enum class OverlayFrameMode
    {
        Continuous,
        Redraw,
        Idle,
    };

    // Optional application UI composed by Engine over the frame clear.
    class EngineOverlay
    {
    public:
        virtual ~EngineOverlay() = default;
        virtual void OnMainWindowClose() noexcept
        {
        }
        virtual void Arrange(uint32_t width, uint32_t height, float dpiScale = 1) noexcept = 0;
        virtual InputCapture HandleInput(std::span<const PlatformEvent> events) = 0;
        // The host can end a failed simulation after its Tick has unwound.
        virtual bool HandleSimulationFailure(const SharedPtr<Scene>&, std::exception_ptr)
        {
            return false;
        }
        virtual std::span<const OverlayView> UpdateViews(const InputState&, float)
        {
            return {};
        }
        // On-demand overlays coalesce owner-thread requests across all their windows.
        virtual void RequestRedraw() noexcept
        {
        }
        // Queried after UpdateViews. Idle preserves the last image unless the host needs a repaint.
        virtual OverlayFrameMode GetFrameMode() const noexcept
        {
            return OverlayFrameMode::Continuous;
        }
        virtual SharedPtr<const Actor> GetOutlinedActor() const noexcept
        {
            return nullptr;
        }
        virtual bool HasAdditionalWindows() const noexcept
        {
            return false;
        }
        virtual bool TickAdditionalWindows(float)
        {
            return false;
        }
        virtual MouseCursor GetMouseCursor() const noexcept
        {
            return MouseCursor::Arrow;
        }
        virtual bool WantsMouseLook() const noexcept
        {
            return false;
        }
        virtual std::optional<MouseMoveEvent> GetMouseLookCapturePoint() const noexcept
        {
            return std::nullopt;
        }
        virtual std::optional<TextInputArea> GetTextInputArea() const noexcept
        {
            return std::nullopt;
        }
        virtual std::span<const SlateColorRect> Paint() = 0;
    };
}
