#pragma once

#include "WindowDesc.h"
#include <cstdint>
#include <span>

namespace libe
{
    class Engine;

    struct ApplicationDesc
    {
        WindowDesc Window;
        void (*Configure)(Engine&) = nullptr;
        // Maximum simulation ticks per second for a Server target.
        uint32_t ServerTickRate = 30;
    };

    // The product supplies one linked configuration hook. Configure runs after Engine initialization.
    ApplicationDesc GetApplicationDesc();

    // Native entry points call this common startup/engine-loop/exception boundary.
    int LaunchApplication(std::span<const char* const> arguments = {}) noexcept;
}
