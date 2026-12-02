#include "MemoryArchive.h"
#include <cstring>
#include <stdexcept>

namespace libe
{
    MemoryWriter::MemoryWriter(ArchiveOptions options) noexcept
        : Archive(ArchiveMode::Saving, options)
    {
    }

    std::size_t MemoryWriter::GetPosition() const noexcept
    {
        return m_data.size();
    }

    std::span<const std::byte> MemoryWriter::GetData() const noexcept
    {
        return m_data;
    }

    void MemoryWriter::WriteBytes(std::span<const std::byte> bytes)
    {
        if (!bytes.empty())
        {
            m_data.insert(m_data.end(), bytes.begin(), bytes.end());
        }
    }

    MemoryReader::MemoryReader(std::span<const std::byte> data, ArchiveOptions options) noexcept
        : Archive(ArchiveMode::Loading, options)
        , m_data(data)
    {
    }

    std::size_t MemoryReader::GetPosition() const noexcept
    {
        return m_position;
    }

    std::optional<std::size_t> MemoryReader::GetRemainingBytes() const noexcept
    {
        return m_data.size() - m_position;
    }

    void MemoryReader::ReadBytes(std::span<std::byte> bytes)
    {
        if (bytes.size() > m_data.size() - m_position)
        {
            throw std::runtime_error("Unexpected end of memory archive.");
        }
        if (!bytes.empty())
        {
            std::memcpy(bytes.data(), m_data.data() + m_position, bytes.size());
            m_position += bytes.size();
        }
    }
}
