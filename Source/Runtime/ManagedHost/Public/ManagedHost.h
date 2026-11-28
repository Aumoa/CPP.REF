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
    // The optional UTF-8 window title is borrowed through the call.
    using NativeApplicationRun = int32_t (*)(void*, const char*) noexcept;

    // Initializes the desktop runtime, enters C#, then calls run on the same owner thread.
    // The managed session is closed before returning; CLR code stays loaded for process lifetime.
    int RunManagedApplication(const ManagedApplicationDesc& desc, const NativeObjectApi& objects,
        NativeApplicationRun run, void* context, std::span<const char* const> arguments = {});
}
