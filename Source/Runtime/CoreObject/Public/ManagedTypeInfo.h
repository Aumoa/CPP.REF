#pragma once

#include "String_.h"
#include <utility>

namespace libe
{
    // Shared immutable CLR identity, without a CLR handle or session dependency.
    class ManagedTypeInfo final
    {
    public:
        ManagedTypeInfo(String fullName, String assemblyName)
            : m_fullName(std::move(fullName))
            , m_assemblyName(std::move(assemblyName))
            , m_qualifiedName(m_fullName + TEXT(", ") + m_assemblyName)
        {
        }

        const String& GetFullName() const noexcept
        {
            return m_fullName;
        }

        const String& GetAssemblyName() const noexcept
        {
            return m_assemblyName;
        }

        // Stable scene identity using the simple assembly name, without version/culture.
        const String& GetQualifiedName() const noexcept
        {
            return m_qualifiedName;
        }

    private:
        String m_fullName;
        String m_assemblyName;
        String m_qualifiedName;
    };
}
