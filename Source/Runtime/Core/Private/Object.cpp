#include <Object.h>

namespace libe::reflection
{
    const Assembly* GetCoreAssembly() noexcept;
}

namespace libe
{
    Object::Object() noexcept = default;

    Object::~Object() noexcept = default;

    const Type* Object::StaticType() noexcept
    {
        static constexpr Type type("libe", "Object", "libe::Object", &reflection::GetCoreAssembly);
        return &type;
    }

    const Type* Object::GetType() const noexcept
    {
        return StaticType();
    }
}
