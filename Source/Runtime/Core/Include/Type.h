#pragma once

#include <Assembly.h>
#include <string_view>

namespace libe
{
    // Immutable metadata whose string views refer to static storage.
    class Type final
    {
    public:
        constexpr Type(std::string_view namespaceName, std::string_view name, std::string_view fullName,
            const Assembly* (*getAssembly)() noexcept, const Type* (*getBaseType)() noexcept = nullptr) noexcept
            : m_namespace(namespaceName), m_name(name), m_fullName(fullName), m_getAssembly(getAssembly), m_getBaseType(getBaseType)
        {
        }

        constexpr std::string_view GetNamespace() const noexcept
        {
            return m_namespace;
        }

        constexpr std::string_view GetName() const noexcept
        {
            return m_name;
        }

        constexpr std::string_view GetFullName() const noexcept
        {
            return m_fullName;
        }

        const Assembly* GetAssembly() const noexcept
        {
            return m_getAssembly();
        }

        const Type* GetBaseType() const noexcept
        {
            return m_getBaseType == nullptr ? nullptr : m_getBaseType();
        }

    private:
        std::string_view m_namespace;
        std::string_view m_name;
        std::string_view m_fullName;
        const Assembly* (*m_getAssembly)() noexcept;
        const Type* (*m_getBaseType)() noexcept;
    };
}
