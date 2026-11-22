#include "PlatformLibrary.h"
#include <dlfcn.h>
#include <stdexcept>

namespace libe
{
    PlatformLibrary::PlatformLibrary(const std::filesystem::path& path)
        : m_handle(dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL))
    {
        if (m_handle == nullptr)
        {
            throw std::runtime_error(dlerror());
        }
    }

    PlatformLibrary::~PlatformLibrary() noexcept
    {
        dlclose(m_handle);
    }

    void* PlatformLibrary::GetSymbol(const char* name) const
    {
        dlerror();
        void* const symbol = dlsym(m_handle, name);
        if (const auto* error = dlerror())
        {
            throw std::runtime_error(error);
        }

        return symbol;
    }
}
