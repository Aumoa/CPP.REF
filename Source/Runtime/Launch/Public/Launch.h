#pragma once

#include "PlatformDefines.h"
#if PLATFORM_ANDROID || PLATFORM_IOS
#include "WindowSurface.h"
#else
#include "WindowDesc.h"
#include <cstdint>
#include <span>
#endif

namespace libe
{
#if PLATFORM_ANDROID || PLATFORM_IOS
    class RhiSwapchain;

    struct ApplicationDesc
    {
        // Record and present one frame synchronously. Both arguments are borrowed for this call.
        void (*Render)(RhiSwapchain&, const WindowSurface&);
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
