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
            uint32_t header = 0x3141524c; // LRA1: named binary payload protocol v1.
            m_storage << header;
            if (header != 0x3141524c)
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

        void BeginString()
        {
            uint8_t tag = 0x80;
            m_storage << tag;
            if (tag != 0x80)
            {
                throw std::runtime_error("Binary archive string schema mismatch.");
            }
        }

        void TransferScalar(ArchiveScalar kind, std::span<std::byte> bytes)
        {
            auto tag = static_cast<uint8_t>(kind);
            auto width = static_cast<uint8_t>(bytes.size());
            m_storage << tag << width;
            if (tag != static_cast<uint8_t>(kind) || width != bytes.size())
            {
                throw std::runtime_error("Binary archive scalar schema mismatch.");
            }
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

        bool BeginField(std::string_view name)
        {
            // Stable field identity catches changed field order/names before consuming the value.
            uint64_t identity = 14695981039346656037ull;
            for (const unsigned char character : name)
            {
                identity = (identity ^ character) * 1099511628211ull;
            }
            auto encoded = identity;
            m_storage << encoded;
            if (encoded != identity)
            {
                throw std::runtime_error("Binary archive field schema mismatch.");
            }
            return true;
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
