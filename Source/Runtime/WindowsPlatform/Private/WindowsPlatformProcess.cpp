#include "PlatformProcess.h"

#pragma push_macro("TEXT")
#undef TEXT
#include <Windows.h>
#pragma pop_macro("TEXT")
#include <algorithm>
#include <cstdio>
#include <memory>
#include <system_error>
#include <thread>
#include <vector>

namespace libe
{
    std::filesystem::path PlatformProcess::GetExecutablePath()
    {
        std::vector<wchar_t> buffer(512);
        for (;;)
        {
            const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
            if (length == 0)
            {
                throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "GetModuleFileNameW");
            }

            if (length < buffer.size())
            {
                return std::filesystem::path(buffer.data(), buffer.data() + length);
            }

            buffer.resize(buffer.size() * 2);
        }
    }

    void PlatformProcess::SleepUntil(std::chrono::steady_clock::time_point deadline)
    {
        // Each thread arms its own one-shot timer so concurrent sleeps cannot reschedule each other.
        thread_local const std::unique_ptr<void, decltype(&CloseHandle)> timer(
            CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                TIMER_MODIFY_STATE | SYNCHRONIZE), &CloseHandle);

        using Clock = std::chrono::steady_clock;
        using TimerUnit = std::chrono::duration<LONGLONG, std::ratio<1, 10'000'000>>;
        for (auto now = Clock::now(); now < deadline; now = Clock::now())
        {
            // A negative due time is relative, in 100 ns units. Recheck the deadline after waking.
            LARGE_INTEGER due;
            due.QuadPart = -std::chrono::ceil<TimerUnit>(deadline - now).count();
            if (!timer || !SetWaitableTimer(timer.get(), &due, 0, nullptr, nullptr, FALSE) ||
                WaitForSingleObject(timer.get(), INFINITE) != WAIT_OBJECT_0)
            {
                std::this_thread::sleep_until(deadline);
                return;
            }
        }
    }

    void PlatformProcess::WriteError(std::string_view message) noexcept
    {
        std::fwrite(message.data(), 1, message.size(), stderr);
        std::fputc('\n', stderr);
        // Debugger output accepts zero-terminated chunks without allocating a temporary string.
        char buffer[512];
        while (!message.empty())
        {
            const auto count = (std::min)(message.size(), sizeof(buffer) - 1);
            message.copy(buffer, count);
            buffer[count] = '\0';
            OutputDebugStringA(buffer);
            message.remove_prefix(count);
        }

        OutputDebugStringA("\n");
    }
}
