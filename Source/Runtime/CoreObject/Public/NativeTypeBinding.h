#pragma once
#include "Type.h"

namespace libe::bindings
{
    inline const Type* TypeToBoundary(const Type& value) noexcept
    {
        return &value;
    }

    // The binding session supplies a live immutable metadata pointer.
    inline const Type& TypeFromBoundary(const Type* value) noexcept
    {
        return *value;
    }
}
