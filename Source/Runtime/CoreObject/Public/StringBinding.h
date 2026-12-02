#pragma once

#include "String_.h"
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>

namespace libe::bindings
{
    // Return-only wire value. The receiving converter consumes the allocation once.
    struct StringResult
    {
        const char16_t* Data;
        std::size_t Length;
        void (*Release)(const char16_t*) noexcept;
    };

    inline void ReleaseStringResult(const char16_t* data) noexcept
    {
        std::free(const_cast<char16_t*>(data));
    }

    inline StringResult StringToBoundary(const String& value)
    {
        if (value.IsEmpty())
        {
            return StringResult
            {
            };
        }

        const auto sizeBytes = value.Length() * sizeof(char16_t);
        auto* data = static_cast<char16_t*>(std::malloc(sizeBytes));
        if (data == nullptr)
        {
            throw std::bad_alloc();
        }
        std::memcpy(data, value.Data(), sizeBytes);
        return StringResult
        {
            .Data = data,
            .Length = value.Length(),
            .Release = &ReleaseStringResult,
        };
    }

    inline String StringFromBoundary(StringResult value)
    {
        const std::unique_ptr<const char16_t, decltype(value.Release)> allocation(value.Data, value.Release);
        return value.Length == 0 ? String() : String(value.Data, value.Length);
    }
}
