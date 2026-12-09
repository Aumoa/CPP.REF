#include "Type.h"
#include "Object.h"
#include "SharedRef.h"
#include <stdexcept>

namespace libe
{
    bool Type::IsAssignableFrom(const Type& candidate) const noexcept
    {
        for (auto* current = &candidate; current != nullptr; current = current->GetBaseType())
        {
            if (current == this)
            {
                return true;
            }
        }
        return false;
    }

    bool Type::IsExactNativeType(const Object& object) const noexcept
    {
        return m_nativeType && *m_nativeType == typeid(object);
    }

    SharedRef<Object> Type::CreateInstance() const
    {
        if (m_createInstance == nullptr)
        {
            throw std::invalid_argument("The native type has no accessible concrete parameterless constructor.");
        }
        return m_createInstance();
    }
}
