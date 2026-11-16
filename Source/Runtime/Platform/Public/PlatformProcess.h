#pragma once

#include <filesystem>
#include <string_view>

namespace libe
{
    class PlatformProcess final
    {
    public:
        PlatformProcess() = delete;

        static std::filesystem::path GetExecutablePath();
        static void WriteError(std::string_view message) noexcept;
    };
}
