#pragma once

#include "Archive.h"

namespace libe
{
    // Serializer is native RAII policy state; Object dispatch remains virtual through Archive.
    template<class Serializer>
    class BasicArchive final : public Archive
    {
    public:
        template<class... Arguments>
        explicit BasicArchive(Arguments&&... arguments)
            : Archive(Serializer::Mode)
            , m_serializer(std::forward<Arguments>(arguments)...)
        {
        }

        template<class... Arguments>
        BasicArchive(ArchiveOptions options, std::in_place_t, Arguments&&... arguments)
            : Archive(Serializer::Mode, options)
            , m_serializer(std::forward<Arguments>(arguments)...)
        {
            if constexpr (requires { m_serializer.Configure(options); })
            {
                m_serializer.Configure(options);
            }
        }

        virtual std::optional<std::size_t> GetRemainingBytes() const noexcept override
        {
            return m_serializer.GetRemainingBytes();
        }

        Serializer& GetSerializer() noexcept
        {
            return m_serializer;
        }

        const Serializer& GetSerializer() const noexcept
        {
            return m_serializer;
        }

        virtual std::size_t GetPosition() const noexcept override
        {
            return m_serializer.GetPosition();
        }

        virtual void ReadBytes(std::span<std::byte> bytes) override
        {
            m_serializer.ReadBytes(bytes);
        }

        virtual void WriteBytes(std::span<const std::byte> bytes) override
        {
            m_serializer.WriteBytes(bytes);
        }

    protected:
        virtual void BeginSchema(const ArchiveSchema& schema) override
        {
            if constexpr (!Serializer::Structured)
            {
                m_serializer.BeginSchema(schema);
            }
        }

        virtual bool UsesFieldNames() const noexcept override
        {
            return Serializer::Structured;
        }

        virtual bool BeginNamedSlot(const ArchiveSchema& field) override
        {
            if constexpr (requires { m_serializer.BeginField(field.GetKey(), field.GetFormerKey()); })
            {
                return m_serializer.BeginField(field.GetKey(), field.GetFormerKey());
            }
            else
            {
                return BeginField(field.GetKey());
            }
        }

        virtual bool BeginField(std::string_view name) override
        {
            return m_serializer.BeginField(name);
        }

        virtual void EndField() noexcept override
        {
            m_serializer.EndField();
        }

        virtual void TransferScalar(ArchiveScalar kind, std::span<std::byte> bytes) override
        {
            m_serializer.TransferScalar(kind, bytes);
        }

        virtual void TransferString(String& value) override
        {
            if constexpr (Serializer::Structured)
            {
                m_serializer.TransferString(value);
            }
            else
            {
                Archive::TransferString(value);
            }
        }

    private:
        Serializer m_serializer;
    };
}
