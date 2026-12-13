#include "Log.h"
#include "LogFile.h"
#include "Internal/LogHistory.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <deque>
#include <mutex>

namespace libe
{
    namespace
    {
        using detail::LogEntry;
        using detail::LogLevel;
        constexpr std::size_t kHistoryLimit = 2000;

        struct LogState
        {
            std::mutex Mutex;
            std::deque<LogEntry> Entries;
            detail::LogFile File;
            uint64_t Sequence = 0;
        };

        LogState& GetLog()
        {
            static LogState state;
            return state;
        }

        // Keep each record on one UTF-8 line, including embedded nulls and malformed UTF-16.
        void AppendText(std::string& line, std::u16string_view text)
        {
            for (std::size_t index = 0; index < text.size(); ++index)
            {
                uint32_t c = text[index];
                if (c >= 0xd800 && c <= 0xdbff && index + 1 < text.size() &&
                    text[index + 1] >= 0xdc00 && text[index + 1] <= 0xdfff)
                {
                    c = 0x10000 + ((c - 0xd800) << 10) + (text[++index] - 0xdc00);
                }
                if (c == '\\')
                {
                    line += "\\\\";
                }
                else if (c < 32 || (c >= 0xd800 && c <= 0xdfff))
                {
                    line += fmt::format("\\u{:04x}", c);
                }
                else if (c < 0x80)
                {
                    line.push_back(static_cast<char>(c));
                }
                else
                {
                    if (c >= 0x10000)
                    {
                        line.push_back(static_cast<char>(0xf0 | (c >> 18)));
                        line.push_back(static_cast<char>(0x80 | ((c >> 12) & 63)));
                    }
                    else if (c >= 0x800)
                    {
                        line.push_back(static_cast<char>(0xe0 | (c >> 12)));
                    }
                    if (c >= 0x800)
                    {
                        line.push_back(static_cast<char>(0x80 | ((c >> 6) & 63)));
                    }
                    else
                    {
                        line.push_back(static_cast<char>(0xc0 | (c >> 6)));
                    }
                    line.push_back(static_cast<char>(0x80 | (c & 63)));
                }
            }
        }

        void WriteLine(detail::LogFile& file, const LogEntry& entry)
        {
            constexpr const char* kLevels[] =
            {
                "Info", "Warning", "Error",
            };
            std::string line;
            AppendText(line, entry.Time);
            line += fmt::format("Z [{}] [", kLevels[static_cast<unsigned>(entry.Level)]);
            AppendText(line, entry.Category);
            line += "] ";
            AppendText(line, entry.Message);
            line += '\n';
            file.Append(line);
        }

        void Write(LogLevel level, std::u16string_view message, std::u16string_view category) noexcept
        {
            try
            {
                using namespace std::chrono;
                auto& log = GetLog();
                const std::lock_guard lock(log.Mutex);
                const auto now = floor<milliseconds>(system_clock::now());
                const hh_mm_ss time(now - floor<days>(now));
                log.Entries.push_back(LogEntry
                {
                    .Sequence = log.Sequence + 1,
                    .Level = level,
                    .Time = String::Format(u"{:02}:{:02}:{:02}.{:03}", time.hours().count(),
                        time.minutes().count(), time.seconds().count(), time.subseconds().count()),
                    .Category = String(category),
                    .Message = String(message),
                });
                ++log.Sequence;
                if (log.Entries.size() > kHistoryLimit)
                {
                    log.Entries.pop_front();
                }
                if (log.File.IsOpen())
                {
                    WriteLine(log.File, log.Entries.back());
                }
            }
            catch (...)
            {
                std::fputs("Could not record a log message.\n", stderr);
            }
        }
    }

    void Log::Info(std::u16string_view message, std::u16string_view category) noexcept
    {
        Write(LogLevel::Info, message, category);
    }

    void Log::Warning(std::u16string_view message, std::u16string_view category) noexcept
    {
        Write(LogLevel::Warning, message, category);
    }

    void Log::Error(std::u16string_view message, std::u16string_view category) noexcept
    {
        Write(LogLevel::Error, message, category);
    }

    void detail::LogException(std::u16string_view context, std::string_view what, std::u16string_view category) noexcept
    {
        try
        {
            std::u16string text(context);
            text += u": ";
            for (std::size_t index = 0; index < what.size();)
            {
                const auto first = static_cast<unsigned char>(what[index++]);
                if (first < 128)
                {
                    text.push_back(first);
                    continue;
                }
                const int count = first < 0xc2 || first > 0xf4 ? 0 : first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
                uint32_t scalar = first & (0x3f >> count);
                int remaining = count;
                while (remaining && index < what.size() && (what[index] & 0xc0) == 0x80)
                {
                    scalar = (scalar << 6) | (what[index++] & 63);
                    --remaining;
                }
                if (!count || remaining || (count == 2 && scalar < 0x800) || (count == 3 && scalar < 0x10000) ||
                    (scalar >= 0xd800 && scalar <= 0xdfff) || scalar > 0x10ffff)
                {
                    scalar = 0xfffd;
                }
                if (scalar > 0xffff)
                {
                    scalar -= 0x10000;
                    text.push_back(static_cast<char16_t>(0xd800 + (scalar >> 10)));
                    scalar = 0xdc00 + (scalar & 1023);
                }
                text.push_back(static_cast<char16_t>(scalar));
            }
            Log::Error(text, category);
        }
        catch (...)
        {
            Log::Error(context, category);
        }
    }

    void detail::StartLogFile(const std::filesystem::path& executable) noexcept
    {
        try
        {
            auto& log = GetLog();
            const std::lock_guard lock(log.Mutex);
            if (!log.File.Open(executable))
            {
                std::fputs("Could not open the application log.\n", stderr);
                return;
            }
            for (const auto& entry : log.Entries)
            {
                if (!log.File.IsOpen())
                {
                    break;
                }
                WriteLine(log.File, entry);
            }
        }
        catch (...)
        {
            std::fputs("Could not initialize the application log.\n", stderr);
        }
    }

    uint64_t detail::LatestLogSequence()
    {
        auto& log = GetLog();
        const std::lock_guard lock(log.Mutex);
        return log.Sequence;
    }

    std::vector<detail::LogEntry> detail::ReadLogAfter(uint64_t sequence)
    {
        auto& log = GetLog();
        const std::lock_guard lock(log.Mutex);
        const auto first = std::ranges::upper_bound(log.Entries, sequence, {}, &LogEntry::Sequence);
        return std::vector<LogEntry>(first, log.Entries.end());
    }
}
