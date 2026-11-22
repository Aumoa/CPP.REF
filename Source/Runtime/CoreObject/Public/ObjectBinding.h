#pragma once

#include "SharedRef.h"
#include <cstdint>
#include <cstring>
#include <limits>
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

    // Scalar call slots preserve 32-bit int/float bits; bool is explicitly encoded as 0/1.
    static_assert(sizeof(int) == sizeof(uint32_t));
    static_assert(sizeof(float) == sizeof(uint32_t) && std::numeric_limits<float>::is_iec559);

    struct NativeObjectMethod
    {
        std::u16string_view Name;
        void (*Invoke)(Object&, const uint32_t*, uint32_t*);
    };

    using NativeObjectMethodLookup = const NativeObjectMethod* (*)(std::u16string_view);
    using NativeObjectFactoryLookup = SharedPtr<Object> (*)(std::u16string_view);

    // Versioned C ABI: no C++ or CLR exception unwinds through these functions.
    // Handles are owned opaque leases, never Object pointers or independently adopted references.
    // Start/Create/query/Collect/Stop are owner-thread operations. Release may run on foreign
    // threads while active. The host serializes Stop against releases and prevents later calls;
    // all remaining leases become invalid at Stop. The C# session provides that gate.
    // ABI callers supply valid output pointers and live leases of the appropriate kind.
    // Resolved method handles are immutable table entries valid while native code remains loaded.
    // Generated method handles must belong to the receiver's native inheritance chain.
    // InvokeMethod arguments match the generated signature and remain valid for the call;
    // an empty argument sequence may be nullptr. A void result may also be nullptr.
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
        int32_t (*ResolveMethod)(const char16_t*, uint32_t, const NativeObjectMethod**, void**) noexcept;
        int32_t (*InvokeMethod)(void*, const NativeObjectMethod*, const uint32_t*, uint32_t*, void**) noexcept;
    };

    template<class T>
    T ReadBindingValue(const void* source) noexcept
    {
        static_assert(std::is_trivial_v<T> && std::is_standard_layout_v<T>);
        T value{};
        std::memcpy(&value, source, sizeof(T));
        return value;
    }

    template<class T>
    void WriteBindingValue(void* destination, const T& value) noexcept
    {
        static_assert(std::is_trivial_v<T> && std::is_standard_layout_v<T>);
        std::memcpy(destination, &value, sizeof(T));
    }

    const NativeObjectApi* GetObjectBindingApi(NativeObjectFactoryLookup lookup, NativeObjectMethodLookup methods) noexcept;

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
