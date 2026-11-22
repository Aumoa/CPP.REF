#pragma once

#include <filesystem>

namespace libe
{
    // Scoped loader reference. Borrowed symbols remain valid while the library is loaded.
    class PlatformLibrary final
    {
    public:
        explicit PlatformLibrary(const std::filesystem::path& path);
        ~PlatformLibrary() noexcept;
        PlatformLibrary(const PlatformLibrary&) = delete;
        PlatformLibrary& operator=(const PlatformLibrary&) = delete;

        void* GetSymbol(const char* name) const;

    private:
        void* m_handle;
    };
}
