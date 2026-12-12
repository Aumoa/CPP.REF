#pragma once

#include "NativeGameApi.h"
#include <chrono>
#include <filesystem>
#include <string_view>

namespace libe
{
    class PlatformProcess final
    {
    public:
        PlatformProcess() = delete;

        LIBE_GAME_API static std::filesystem::path GetExecutablePath();
        // Block the calling thread until the monotonic deadline. A past deadline returns immediately.
        static void SleepUntil(std::chrono::steady_clock::time_point deadline);
        static void WriteError(std::string_view message) noexcept;
    };
}
