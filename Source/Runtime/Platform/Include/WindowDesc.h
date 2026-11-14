#pragma once

#include <cstdint>
#include <string>

namespace libe
{
    struct WindowDesc
    {
        std::string m_title = "libeEngine";
        uint32_t m_width = 1280;
        uint32_t m_height = 720;
    };
}
