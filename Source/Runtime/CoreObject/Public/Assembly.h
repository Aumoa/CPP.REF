#pragma once

#include <span>
#include <string_view>

namespace libe
{
    class Type;

    // Immutable module metadata. The supplied name and type array must outlive the Assembly.
    class Assembly final
    {
    public:
        constexpr Assembly(std::string_view name, std::span<const Type* const> types) noexcept
            : m_name(name), m_types(types)
        {
        }

        constexpr std::string_view GetName() const noexcept
        {
            return m_name;
        }

        constexpr std::span<const Type* const> GetTypes() const noexcept
        {
            return m_types;
        }

    private:
        std::string_view m_name;
        std::span<const Type* const> m_types;
    };
}
