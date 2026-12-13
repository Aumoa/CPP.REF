#pragma once

#include "PlatformDefines.h"
#include "WindowDesc.h"
#include <cstdint>
#include <span>
#if PLATFORM_ANDROID || PLATFORM_IOS
#include "PlatformEvent.h"
#include "WindowSurface.h"
#include <functional>
#endif

namespace libe
{
    class Engine;

#if PLATFORM_ANDROID || PLATFORM_IOS
    class RhiDevice;
    class RhiSwapchain;

    struct MobileFrame
    {
        // Zero on the first frame and after suspension.
        double DeltaSeconds;
        // Ordered changes since the previous frame, borrowed until RenderFrame returns.
        std::span<const TouchEvent> Touches;
    };

    // Record and present synchronously. All arguments are borrowed for one frame.
    using RenderFrame = std::function<void(RhiSwapchain&, const WindowSurface&, const MobileFrame&)>;
#endif

    struct ApplicationDesc
    {
        WindowDesc Window = {};
        void (*Configure)(Engine&) = nullptr;
        // Maximum simulation ticks per second for a Server target.
        uint32_t ServerTickRate = 30;
#if PLATFORM_ANDROID || PLATFORM_IOS
        // Only for standalone RHI probes that omit Engine from their target.
        RenderFrame (*CreateRenderer)(RhiDevice&) = nullptr;
#endif
    };

#if !PLATFORM_ANDROID && !PLATFORM_IOS
    // Native entry points call this common startup/engine-loop/exception boundary.
    int LaunchApplication(std::span<const char* const> arguments = {}) noexcept;
#endif

    // The product supplies one linked configuration hook.
    ApplicationDesc GetApplicationDesc();
}
