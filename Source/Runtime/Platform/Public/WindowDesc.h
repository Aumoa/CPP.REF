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

    struct WindowDesc
    {
        std::string Title = "libeEngine";
        uint32_t Width = 1280;
        uint32_t Height = 720;
        std::optional<WindowPoint> Position = std::nullopt;
    };
}
