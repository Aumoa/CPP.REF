#include "LogFile.h"
#include "PlatformDefines.h"
#include <fmt/format.h>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <random>
#if PLATFORM_WINDOWS
#include <share.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace libe::detail
{
    namespace
    {
        namespace fs = std::filesystem;
        using namespace std::chrono;

        days Retention()
        {
            constexpr auto kName = "LIBE_LOG_RETENTION_DAYS";
            constexpr days kDefault(30);
#if PLATFORM_WINDOWS
            char buffer[32];
            std::size_t length = 0;
            if (getenv_s(&length, buffer, sizeof(buffer), kName) != 0)
            {
                return days::zero();
            }
            const char* value = length ? buffer : nullptr;
#else
            const char* value = std::getenv(kName);
#endif
            if (!value)
            {
                return kDefault;
            }
            const std::string_view text(value);
            unsigned count = 0;
            const auto result = std::from_chars(text.data(), text.data() + text.size(), count);
            if (result.ec != std::errc() || result.ptr != text.data() + text.size() || count > 36500)
            {
                return days::zero();
            }
            return days(count);
        }

        bool IsSessionName(const fs::path& filename, const fs::path& stem)
        {
            // Match exactly <stem>-YYYYMMDD-HHMMSS-xxxxxxxx.log in the native path encoding.
            const auto& name = filename.native();
            const auto offset = stem.native().size();
            if (!name.starts_with(stem.native()) || name.size() != offset + 29 || filename.extension() != ".log")
            {
                return false;
            }
            for (std::size_t i = 0; i < 25; ++i)
            {
                const auto ch = name[offset + i];
                if (i == 0 || i == 9 || i == 16)
                {
                    if (ch != '-')
                    {
                        return false;
                    }
                }
                else if (!(ch >= '0' && ch <= '9') && !(i > 16 && ch >= 'a' && ch <= 'f'))
                {
                    return false;
                }
            }
            const auto number = [&](std::size_t start, std::size_t digits)
            {
                unsigned value = 0;
                for (std::size_t i = 0; i < digits; ++i)
                {
                    value = value * 10 + static_cast<unsigned>(name[offset + start + i] - '0');
                }
                return value;
            };
            const auto date = year(static_cast<int>(number(1, 4))) / month(number(5, 2)) / day(number(7, 2));
            return date.ok() && number(10, 2) < 24 && number(12, 2) < 60 && number(14, 2) < 60;
        }

        void RemoveExpired(const fs::path& directory, const fs::path& stem, const fs::path& current)
        {
            const auto retention = Retention();
            std::error_code error;
            if (retention == days::zero() || !fs::is_directory(fs::symlink_status(directory, error)))
            {
                return;
            }

            const auto cutoff = fs::file_time_type::clock::now() - retention;
            for (fs::directory_iterator it(directory, error), end; !error && it != end; it.increment(error))
            {
                const auto& path = it->path();
                if (path == current || !IsSessionName(path.filename(), stem) ||
                    !fs::is_regular_file(it->symlink_status(error)) || error)
                {
                    continue;
                }
                const auto modified = it->last_write_time(error);
                if (error || modified >= cutoff)
                {
                    continue;
                }

#if PLATFORM_WINDOWS
                // The CRT opens writers without delete sharing, including earlier engine versions.
                _wremove(path.c_str());
#else
                // Cooperating writers hold the lock until close. Never wait on another session.
                const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
                if (fd >= 0)
                {
                    if (flock(fd, LOCK_EX | LOCK_NB) == 0)
                    {
                        ::unlink(path.c_str());
                    }
                    ::close(fd);
                }
#endif
            }
        }
    }

    bool LogFile::Open(const fs::path& executable)
    {
        const auto now = floor<seconds>(system_clock::now());
        const auto day = floor<days>(now);
        const year_month_day date(day);
        const hh_mm_ss time(now - day);
#if PLATFORM_WINDOWS
        const auto stem = executable.stem();
#else
        // Dots are part of the product name on Unix (e.g. libe.EditorEngine).
        const auto stem = executable.filename();
#endif
        auto name = stem;
        name += fmt::format("-{:04}{:02}{:02}-{:02}{:02}{:02}-{:08x}.log",
            int(date.year()), unsigned(date.month()), unsigned(date.day()), time.hours().count(),
            time.minutes().count(), time.seconds().count(), std::random_device{}());

        const auto open = [&](const fs::path& directory)
        {
            std::error_code error;
            fs::create_directories(directory, error);
            if (error)
            {
                return false;
            }

            const auto path = directory / name;
#if PLATFORM_WINDOWS
            m_file.reset(_wfsopen(path.c_str(), L"wbx", _SH_DENYWR));
#else
            m_file.reset(std::fopen(path.c_str(), "wbx"));
            if (m_file && flock(fileno(m_file.get()), LOCK_EX | LOCK_NB) != 0)
            {
                m_file.reset();
            }
#endif
            if (!m_file)
            {
                return false;
            }
            RemoveExpired(directory, stem, path);
            return true;
        };
        return open(executable.parent_path() / "Logs") || open(fs::temp_directory_path() / "libe" / "Logs");
    }

    bool LogFile::IsOpen() const noexcept
    {
        return m_file != nullptr;
    }

    void LogFile::Append(std::string_view line) noexcept
    {
        if (std::fwrite(line.data(), 1, line.size(), m_file.get()) != line.size() || std::fflush(m_file.get()) != 0)
        {
            m_file.reset();
            std::fputs("Could not write the application log.\n", stderr);
        }
    }
}
