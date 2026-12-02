#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace libe
{
    // Coordinates use the native desktop coordinate system.
    struct WindowPoint
    {
        double X = 0;
        double Y = 0;
    };

    struct WindowGeometry
    {
        WindowPoint Position;
        uint32_t Width = 0;
        uint32_t Height = 0;
    };

    // Normal (unmaximized) bounds in the backend's native desktop coordinates.
    // The size describes the frame on Win32 and Cocoa and the X11 client on Linux.
    struct WindowPlacement
    {
        WindowGeometry Normal;
        bool IsMaximized = false;
        // A desktop point on the display that hosted the window when it was saved.
        std::optional<WindowPoint> Display = std::nullopt;
    };

    struct WindowDesc
    {
        std::string Title = "libeEngine";
        uint32_t Width = 1280;
        uint32_t Height = 720;
        std::optional<WindowPoint> Position = std::nullopt;
        std::optional<WindowPlacement> Placement = std::nullopt;
    };
}
