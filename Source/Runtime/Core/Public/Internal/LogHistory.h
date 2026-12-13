#pragma once

#include "String_.h"
#include <cstdint>
#include <filesystem>
#include <vector>

namespace libe::detail
{
    enum class LogLevel
    {
        Info,
        Warning,
        Error,
    };

    struct LogEntry
    {
        uint64_t Sequence;
        LogLevel Level;
        String Time;
        String Category;
        String Message;
    };

    // Launch opens a single process log before managed startup.
    void StartLogFile(const std::filesystem::path& executable) noexcept;
    void LogException(std::u16string_view context, std::string_view what,
        std::u16string_view category) noexcept;

    // Snapshots own their text. No UI callbacks run on the logging thread.
    uint64_t LatestLogSequence();
    std::vector<LogEntry> ReadLogAfter(uint64_t sequence);
}
