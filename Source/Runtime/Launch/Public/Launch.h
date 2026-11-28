#pragma once

#include "WindowDesc.h"
#include <span>

namespace libe
{
    class Engine;

    struct ApplicationDesc
    {
        WindowDesc Window;
        void (*Configure)(Engine&) = nullptr;
    };

    // The product supplies one linked configuration hook. Configure runs after Engine initialization.
    ApplicationDesc GetApplicationDesc();

    // Native entry points call this common startup/engine-loop/exception boundary.
    int LaunchApplication(std::span<const char* const> arguments = {}) noexcept;
}
