#pragma once

#include <cstdint>

namespace libe
{
    enum class WindowSystem
    {
        Unknown,
        Win32,
        Xlib,
        Cocoa,
        Android,
    };

    // Borrowed native handles. Valid only while their PlatformApplication window is alive.
    // Cocoa uses the content NSView. Android borrows the activity's ANativeWindow.
    // Dimensions are drawable backing pixels.
    // Zero extent means that presentation must be suspended (for example while minimized).
    struct WindowSurface
    {
        WindowSystem System = WindowSystem::Unknown;
        void* DisplayHandle = nullptr;
        uintptr_t WindowHandle = 0;
        uint32_t Width = 0;
        uint32_t Height = 0;
        // Output pixels per logical UI unit, selected for this window.
        float DpiScale = 1;
    };
}
