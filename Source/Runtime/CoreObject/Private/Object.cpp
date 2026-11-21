#include "Object.h"
#include "ObjectReferencer.h"
#include <stdexcept>

namespace libe::reflection
{
    const Assembly* GetCoreObjectAssembly() noexcept;
}

namespace libe
{
    Object::Object() noexcept = default;

    Object::~Object() noexcept
    {
        if (m_referencer != nullptr)
        {
            m_referencer->ObjectDestroyed();
        }
    }

    const ObjectReferencer* Object::GetReferencer() const noexcept
    {
        return m_referencer;
    }

    bool Object::Destroy()
    {
        if (m_referencer == nullptr)
        {
            throw std::logic_error("Reference destruction requires a MakeShared-created Object.");
        }

        return m_referencer->Destroy();
    }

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
