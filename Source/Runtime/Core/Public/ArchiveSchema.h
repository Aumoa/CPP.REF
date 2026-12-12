#pragma once

#include "NativeGameApi.h"

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <span>
#include <type_traits>
#include <vector>

namespace libe
{
    class String;

    enum class ArchiveScalar : uint8_t
    {
        Unsigned = 0,
        Signed = 1,
        Floating = 2,
        Boolean = 3,
        String = 4,
        Record = 5,
    };

    class ArchiveSchema;
    LIBE_GAME_API uint64_t CalculateArchiveSchemaIdentity(const ArchiveSchema& schema) noexcept;

    // Immutable after construction; neither fields nor ordinal order can be edited by callers.
    class ArchiveSchema final
    {
    public:
        explicit ArchiveSchema(ArchiveScalar kind = ArchiveScalar::Record, uint8_t width = 0,
            std::string name = {}, std::vector<ArchiveSchema> fields = {})
            : m_kind(kind), m_width(width), m_name(std::move(name)), m_fields(std::move(fields)),
              m_identity(CalculateArchiveSchemaIdentity(*this))
        {
        }
        ArchiveSchema(const ArchiveSchema&) = default;
        ArchiveSchema(ArchiveSchema&&) noexcept = default;
        ArchiveSchema& operator=(const ArchiveSchema&) = delete;
        ArchiveSchema& operator=(ArchiveSchema&&) = delete;

        ArchiveScalar GetKind() const noexcept
        {
            return m_kind;
        }
        uint8_t GetWidth() const noexcept
        {
            return m_width;
        }
        std::string_view GetName() const noexcept
        {
            return m_name;
        }
        std::string_view GetKey() const noexcept
        {
            return m_key;
        }
        std::string_view GetFormerKey() const noexcept
        {
            return m_formerKey;
        }
        std::span<const ArchiveSchema> GetFields() const noexcept
        {
            return m_fields;
        }
        uint64_t GetIdentity() const noexcept
        {
            return m_identity;
        }

    private:
        friend class ArchiveSchemaBuilder;
        ArchiveScalar m_kind;
        uint8_t m_width;
        std::string m_name;
        std::string m_key;
        std::string m_formerKey;
        std::vector<ArchiveSchema> m_fields;
        uint64_t m_identity;
    };

    template<class T>
    const ArchiveSchema& GetArchiveSchema();

    class ArchiveSchemaBuilder
    {
    public:
        explicit ArchiveSchemaBuilder(std::string_view name = {}) : m_name(name)
        {
        }

        void Name(std::string_view name)
        {
            m_name = name;
        }

        void Include(const ArchiveSchema& base)
        {
            for (const auto& record : base.GetFields())
            {
                m_fields.push_back(record);
            }
        }

        void Field(std::string_view name, const ArchiveSchema& schema, std::string_view formerKey = {})
        {
            auto field = schema;
            field.m_key = name;
            field.m_formerKey = formerKey;
            m_fields.push_back(std::move(field));
        }

        template<class T>
        void Field(std::string_view name, std::string_view formerKey = {})
        {
            Field(name, GetArchiveSchema<T>(), formerKey);
        }

        ArchiveSchema Build()
        {
            return ArchiveSchema(ArchiveScalar::Record, 0, std::move(m_name), std::move(m_fields));
        }

    private:
        std::string m_name;
        std::vector<ArchiveSchema> m_fields;
    };

    template<class T>
    const ArchiveSchema& GetArchiveSchema()
    {
        if constexpr (requires { T::StaticArchiveSchema(); })
        {
            return T::StaticArchiveSchema();
        }
        else if constexpr (std::is_enum_v<T>)
        {
            return GetArchiveSchema<std::underlying_type_t<T>>();
        }
        else
        {
            static const ArchiveSchema schema = []
            {
                if constexpr (std::integral<T> || std::floating_point<T> || std::same_as<T, String>)
                {
                    if constexpr (std::same_as<T, String>)
                    {
                        return ArchiveSchema(ArchiveScalar::String);
                    }
                    else
                    {
                        constexpr auto kind = std::same_as<T, bool> ? ArchiveScalar::Boolean :
                            std::floating_point<T> ? ArchiveScalar::Floating :
                            std::is_signed_v<T> ? ArchiveScalar::Signed : ArchiveScalar::Unsigned;
                        return ArchiveSchema(kind, static_cast<uint8_t>(sizeof(T)));
                    }
                }
                else
                {
                    ArchiveSchemaBuilder builder;
                    DescribeArchive(builder, std::type_identity<T>());
                    return builder.Build();
                }
            }();
            return schema;
        }
    }
}
