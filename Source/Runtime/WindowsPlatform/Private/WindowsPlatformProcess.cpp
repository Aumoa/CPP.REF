#include "PlatformProcess.h"

#pragma push_macro("TEXT")
#undef TEXT
#include <Windows.h>
#pragma pop_macro("TEXT")
#include <algorithm>
#include <cstdio>
#include <system_error>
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
