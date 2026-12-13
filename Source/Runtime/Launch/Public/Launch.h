#pragma once

#include "PlatformDefines.h"
#if PLATFORM_ANDROID || PLATFORM_IOS
#include "PlatformEvent.h"
#include "WindowSurface.h"
#include <functional>
#include <span>
#else
#include "WindowDesc.h"
#include <cstdint>
#include <span>
#endif

namespace libe
{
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

    struct ApplicationDesc
    {
        // Launch drops the returned callback and its captures before shutting down the device.
        RenderFrame (*CreateRenderer)(RhiDevice&) = nullptr;
    };
#else
    class Engine;

    struct ApplicationDesc
    {
        WindowDesc Window;
        void (*Configure)(Engine&) = nullptr;
        // Maximum simulation ticks per second for a Server target.
        uint32_t ServerTickRate = 30;
    };

    // Native entry points call this common startup/engine-loop/exception boundary.
    int LaunchApplication(std::span<const char* const> arguments = {}) noexcept;
#endif

    // The product supplies one linked configuration hook.
    ApplicationDesc GetApplicationDesc();
}
