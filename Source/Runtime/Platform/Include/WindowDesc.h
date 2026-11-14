#pragma once

#include <cstdint>
#include <string>

namespace libe
{
    struct WindowDesc
    {
        std::string Title = "libeEngine";
        uint32_t Width = 1280;
        uint32_t Height = 720;
    };
}
