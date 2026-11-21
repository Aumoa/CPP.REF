#pragma once

#include "Type.h"

namespace libe
{
    class ObjectReferencer;
    template<class T> class SharedPtr;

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

        // Only MakeShared-created objects participate in reference ownership.
        const ObjectReferencer* GetReferencer() const noexcept;
        bool Destroy();

        template<class T>
        static bool Destroy(const SharedPtr<T>& object) noexcept;

        static const Type* StaticType() noexcept;
        virtual const Type* GetType() const noexcept;

    protected:
        Object() noexcept;

    private:
        friend class ObjectReferencer;
        ObjectReferencer* m_referencer = nullptr;
    };
}
