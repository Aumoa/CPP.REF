#include "Object.h"

namespace libe::reflection
{
    const Assembly* GetCoreObjectAssembly() noexcept;
}

namespace libe
{
    Object::Object() noexcept = default;

    Object::~Object() noexcept = default;

    const Type* Object::StaticType() noexcept
    {
        static const Type type(String(u"libe"), String(u"Object"), String(u"libe::Object"), &reflection::GetCoreObjectAssembly);
        return &type;
    }

    const Type* Object::GetType() const noexcept
    {
        return StaticType();
    }
}
