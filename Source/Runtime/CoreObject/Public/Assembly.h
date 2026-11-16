#pragma once

#include "String_.h"

#include <span>
#include <utility>

namespace libe
{
    class Type;

    // Immutable module metadata. The supplied type array must outlive the Assembly.
    class Assembly final
    {
    public:
        Assembly(String name, std::span<const Type* const> types) noexcept
            : m_name(std::move(name)), m_types(types)
        {
        }

        const String& GetName() const noexcept
        {
            return m_name;
        }

        std::span<const Type* const> GetTypes() const noexcept
        {
            return m_types;
        }

    private:
        String m_name;
        std::span<const Type* const> m_types;
    };
}
