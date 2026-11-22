#pragma once

#include "SharedPtr.h"
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string_view>

#if defined(_WIN32)
#define LIBE_BINDING_EXPORT __declspec(dllexport)
#else
#define LIBE_BINDING_EXPORT __attribute__((visibility("default")))
#endif

namespace libe
{
    struct NativeObjectFactory
    {
        std::u16string_view Name;
        SharedPtr<Object> (*Create)();
    };

    using NativeObjectFactoryLookup = SharedPtr<Object> (*)(std::u16string_view);

    // Versioned C ABI: no C++ or CLR exception unwinds through these functions.
    // Handles are owned opaque leases, never Object pointers or independently adopted references.
    // Start/Create/query/Collect/Stop are owner-thread operations. Release may run on foreign
    // threads while active. The host serializes Stop against releases and prevents later calls;
    // all remaining leases become invalid at Stop. The C# session provides that gate.
    // ABI callers supply valid output pointers and live leases of the appropriate kind.
    // Release consumes each lease exactly once; arbitrary/stale handles are not validated.
    struct NativeObjectApi
    {
        uint32_t Size;
        uint32_t Version;
        int32_t (*Start)() noexcept;
        int32_t (*Create)(const char16_t*, uint32_t, void**, void**) noexcept;
        int32_t (*IsAlive)(void*, int32_t*, void**) noexcept;
        int32_t (*Destroy)(void*, int32_t*, void**) noexcept;
        void (*Release)(void*) noexcept;
        int32_t (*Collect)() noexcept;
        int32_t (*Stop)() noexcept;
        const char* (*ErrorMessage)(void*, uint32_t*) noexcept;
    };

    const NativeObjectApi* GetObjectBindingApi(NativeObjectFactoryLookup lookup) noexcept;

    template<class T>
    SharedPtr<Object> CreateBindingObject()
    {
        if constexpr (std::derived_from<T, Object> && std::is_default_constructible_v<T>)
        {
            return MakeShared<T>();
        }
        else
        {
            throw std::invalid_argument("The native class has no accessible concrete parameterless constructor.");
        }
    }
}
