#pragma once

#include "Type.h"

namespace libe
{
    // Native root of all engine-managed classes. This bootstrap type is maintained
    // by hand and must not include or require Object.generated.h.
    class Object
    {
    public:
        Object(const Object&) = delete;
        Object(Object&&) = delete;
        virtual ~Object() noexcept;

        Object& operator=(const Object&) = delete;
        Object& operator=(Object&&) = delete;

        static const Type* StaticType() noexcept;
        virtual const Type* GetType() const noexcept;

    protected:
        Object() noexcept;
    };
}
