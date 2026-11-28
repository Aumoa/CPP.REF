#pragma once

#include "ObjectBinding.h"
#include <span>

namespace libe
{
    struct ManagedApplicationDesc
    {
        const char* AssemblyName = nullptr;
    };

    // Generated from the selected Target definition, including the native-only case.
    ManagedApplicationDesc GetManagedApplicationDesc() noexcept;
    using NativeApplicationRun = int32_t (*)(void*) noexcept;

    // Initializes the desktop runtime, enters C#, then calls run on the same owner thread.
    // The managed session is closed before returning; CLR code stays loaded for process lifetime.
    int RunManagedApplication(const ManagedApplicationDesc& desc, const NativeObjectApi& objects,
        NativeApplicationRun run, void* context, std::span<const char* const> arguments = {});
}
