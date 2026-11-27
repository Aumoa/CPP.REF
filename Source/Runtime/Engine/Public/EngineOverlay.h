#pragma once

#include "InputRouter.h"
#include "RhiViewport.h"
#include "SlateDrawData.h"

namespace libe
{
    // Optional application UI composed by Engine after the scene draw.
    class EngineOverlay
    {
    public:
        virtual ~EngineOverlay() = default;
        virtual void Arrange(uint32_t width, uint32_t height) noexcept = 0;
        virtual InputCapture HandleInput(std::span<const PlatformEvent> events) noexcept = 0;
        virtual RhiViewport GetSceneViewport() const noexcept = 0;
        virtual std::span<const SlateColorRect> Paint() = 0;
    };
}
