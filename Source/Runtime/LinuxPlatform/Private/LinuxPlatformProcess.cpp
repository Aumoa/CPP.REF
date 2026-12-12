#include "PlatformProcess.h"

#include <cerrno>
#include <cstdio>
#include <system_error>
#include <thread>
#include <unistd.h>
#include <vector>

namespace libe
{
    std::filesystem::path PlatformProcess::GetExecutablePath()
    {
        std::vector<char> buffer(512);
        for (;;)
        {
            const auto length = readlink("/proc/self/exe", buffer.data(), buffer.size());
            if (length < 0)
            {
                throw std::system_error(errno, std::generic_category(), "readlink(/proc/self/exe)");
            }

            if (static_cast<size_t>(length) < buffer.size())
            {
                return std::filesystem::path(buffer.data(), buffer.data() + length);
            }

            buffer.resize(buffer.size() * 2);
        }
    }

    void PlatformProcess::SleepUntil(std::chrono::steady_clock::time_point deadline)
    {
        std::this_thread::sleep_until(deadline);
    }

    void PlatformProcess::WriteError(std::string_view message) noexcept
    {
        std::fwrite(message.data(), 1, message.size(), stderr);
        std::fputc('\n', stderr);
    }
}
