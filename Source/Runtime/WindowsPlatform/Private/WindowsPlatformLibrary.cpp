#include "PlatformLibrary.h"
#pragma push_macro("TEXT")
#undef TEXT
#include <Windows.h>
#pragma pop_macro("TEXT")
#include <system_error>

namespace libe
{
    PlatformLibrary::PlatformLibrary(const std::filesystem::path& path)
        : m_handle(LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS))
    {
        if (m_handle == nullptr)
        {
            throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "LoadLibraryExW");
        }
    }

    PlatformLibrary::~PlatformLibrary() noexcept
    {
        FreeLibrary(static_cast<HMODULE>(m_handle));
    }

    void* PlatformLibrary::GetSymbol(const char* name) const
    {
        const auto symbol = GetProcAddress(static_cast<HMODULE>(m_handle), name);
        if (symbol == nullptr)
        {
            throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), name);
        }

        return reinterpret_cast<void*>(symbol);
    }
}
