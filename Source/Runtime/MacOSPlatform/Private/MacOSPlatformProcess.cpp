#include "PlatformProcess.h"

#include <mach-o/dyld.h>
#include <cstdio>
#include <stdexcept>
#include <thread>
#include <vector>

namespace libe
{
    std::filesystem::path PlatformProcess::GetExecutablePath()
    {
        uint32_t size = 0;
        _NSGetExecutablePath(nullptr, &size);
        std::vector<char> path(size);
        if (_NSGetExecutablePath(path.data(), &size) != 0)
        {
            throw std::runtime_error("Cannot obtain the executable path.");
        }

        return std::filesystem::canonical(path.data());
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
