#include "Launch.h"
#include "PlatformProcess.h"

#pragma push_macro("TEXT")
#undef TEXT
#include <Windows.h>
#include <Shellapi.h>
#pragma pop_macro("TEXT")
#include <exception>
#include <memory>
#include <vector>

int WINAPI wWinMain(
    _In_ HINSTANCE,
    _In_opt_ HINSTANCE,
    _In_ PWSTR,
    _In_ int)
{
    try
    {
        int count = 0;
        const std::unique_ptr<wchar_t*, decltype(&LocalFree)> arguments(
            CommandLineToArgvW(GetCommandLineW(), &count), LocalFree);
        if (!arguments)
        {
            libe::PlatformProcess::WriteError("Unable to read application arguments.");
            return 1;
        }

        std::vector<std::u8string> utf8;
        utf8.reserve(count - 1);
        for (int index = 1; index < count; ++index)
        {
            utf8.push_back(std::filesystem::path(arguments.get()[index]).u8string());
        }

        std::vector<const char*> pointers;
        pointers.reserve(utf8.size());
        for (const auto& argument : utf8)
        {
            pointers.push_back(reinterpret_cast<const char*>(argument.c_str()));
        }
        return libe::LaunchApplication(pointers);
    }
    catch (const std::exception& exception)
    {
        libe::PlatformProcess::WriteError(exception.what());
        return 1;
    }
}
