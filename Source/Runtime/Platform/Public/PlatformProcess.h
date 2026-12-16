#pragma once

#include "NativeGameApi.h"
#include <chrono>
#include <filesystem>
#include <string_view>

namespace libe
{
    LIBE_BEGIN_HOST_API
    class PLATFORM_API PlatformProcess final
    {
    public:
        PlatformProcess() = delete;

        static std::filesystem::path GetExecutablePath();
        // Block the calling thread until the monotonic deadline. A past deadline returns immediately.
        static void SleepUntil(std::chrono::steady_clock::time_point deadline);
        static void WriteError(std::string_view message) noexcept;
    };
    LIBE_END_HOST_API
}
