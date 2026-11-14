#pragma once

#include <cstdint>

namespace libe
{
    enum class WindowSystem
    {
        Unknown,
        Win32,
        Xlib,
    };

    // Borrowed native handles. Valid only while their PlatformApplication window is alive.
    // Zero extent means that presentation must be suspended (for example while minimized).
    struct WindowSurface
    {
        WindowSystem System = WindowSystem::Unknown;
        void* DisplayHandle = nullptr;
        uintptr_t WindowHandle = 0;
        uint32_t Width = 0;
        uint32_t Height = 0;
    };
}
