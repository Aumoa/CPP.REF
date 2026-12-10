#pragma once

#include "Actor.h"
#include <cstdint>

namespace libe
{
    inline constexpr uint32_t kNativeGameModuleAbi = 1;

    // Borrowed during CreateActors. The editor owns the submitted Actors for this Play.
    struct NativeGameContext
    {
        void* UserData;
        void (*SubmitActor)(void*, const SharedRef<Actor>&);

        void AddActor(const SharedRef<Actor>& actor) const
        {
            SubmitActor(UserData, actor);
        }
    };

    struct NativeGameModuleApi
    {
        void (*CreateActors)(const NativeGameContext& context);
    };

    // Export LibeGetNativeGameModuleApi and return nullptr for an unsupported ABI.
    // The returned table remains valid until the DLL is unloaded.
    using GetNativeGameModuleApi = const NativeGameModuleApi* (*)(uint32_t hostAbi) noexcept;
}
