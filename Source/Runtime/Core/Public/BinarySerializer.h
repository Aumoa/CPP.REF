#pragma once

#include "BasicArchive.h"
#include "MemoryArchive.h"
#include <stdexcept>

namespace libe
{
    template<ArchiveMode Direction>
    class BinarySerializer
    {
    public:
        static constexpr ArchiveMode Mode = Direction;
        static constexpr bool Structured = false;
        using Storage = std::conditional_t<Direction == ArchiveMode::Saving, MemoryWriter, MemoryReader>;

        template<class... Arguments>
        explicit BinarySerializer(Arguments&&... arguments)
            : m_storage(std::forward<Arguments>(arguments)...)
        {
            uint32_t header = 0x3241524c; // LRA2: schema followed by positional values.
            m_storage << header;
            if (header != 0x3241524c)
            {
                throw std::runtime_error("Unsupported binary archive version.");
            }
        }

        std::size_t GetPosition() const noexcept
        {
            return m_storage.GetPosition();
        }

        std::span<const std::byte> GetData() const noexcept requires (Direction == ArchiveMode::Saving)
        {
            return m_storage.GetData();
        }

        std::optional<std::size_t> GetRemainingBytes() const noexcept
        {
            return m_storage.GetRemainingBytes();
        }

        void BeginSchema(const ArchiveSchema& schema)
        {
            auto identity = schema.GetIdentity();
            m_storage << identity;
            if (identity != schema.GetIdentity())
            {
                throw std::runtime_error("Binary archive type schema mismatch.");
            }
        }

        void TransferScalar(ArchiveScalar, std::span<std::byte> bytes)
        {
            m_storage.SerializeBytes(bytes);
        }

        void ReadBytes(std::span<std::byte> bytes)
        {
            m_storage.ReadBytes(bytes);
        }

        void WriteBytes(std::span<const std::byte> bytes)
        {
            m_storage.WriteBytes(bytes);
        }

        bool BeginField(std::string_view)
        {
            throw std::logic_error("Binary archives require a declared schema and ordinal fields.");
        }

        void EndField() noexcept
        {
        }

    private:
        Storage m_storage;
    };

    using BinaryWriter = BasicArchive<BinarySerializer<ArchiveMode::Saving>>;
    using BinaryReader = BasicArchive<BinarySerializer<ArchiveMode::Loading>>;
}
