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
        UIKit,
    };

    // Borrowed native handles. Valid only while their PlatformApplication window is alive.
    // Cocoa and UIKit use the content NSView and UIView respectively. Android borrows ANativeWindow.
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
