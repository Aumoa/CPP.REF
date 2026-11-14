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
        WindowSystem m_system = WindowSystem::Unknown;
        void* m_display = nullptr;
        uintptr_t m_window = 0;
        uint32_t m_width = 0;
        uint32_t m_height = 0;
    };
}
