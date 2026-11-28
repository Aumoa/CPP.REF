#pragma once

#include "InputRouter.h"
#include "PlatformApplication.h"
#include "RenderView.h"
#include "SlateDrawData.h"
#include <optional>

namespace libe
{
    // Optional application UI composed by Engine over the frame clear.
    class EngineOverlay
    {
    public:
        virtual ~EngineOverlay() = default;
        virtual void Arrange(uint32_t width, uint32_t height) noexcept = 0;
        virtual InputCapture HandleInput(std::span<const PlatformEvent> events) = 0;
        virtual std::optional<RenderView> UpdateView(const InputState&, float)
        {
            return std::nullopt;
        }
        virtual MouseCursor GetMouseCursor() const noexcept
        {
            return MouseCursor::Arrow;
        }
        virtual std::span<const SlateColorRect> Paint() = 0;
    };
}
