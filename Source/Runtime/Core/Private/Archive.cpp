#include "Archive.h"
#include "String_.h"
#include <limits>
#include <stdexcept>
#include <string>

namespace libe
{
    Archive::Archive(ArchiveMode mode, ArchiveOptions options) noexcept
        : m_mode(mode)
        , m_options(options)
    {
    }

    std::optional<std::size_t> Archive::GetRemainingBytes() const noexcept
    {
        return std::nullopt;
    }

    void Archive::ReadBytes(std::span<std::byte>)
    {
        throw std::logic_error("This archive backend does not implement reading.");
    }

    void Archive::WriteBytes(std::span<const std::byte>)
    {
        throw std::logic_error("This archive backend does not implement writing.");
    }

    void Archive::SerializeBytes(std::span<std::byte> bytes)
    {
        if (IsLoading())
        {
            ReadBytes(bytes);
        }
        else
        {
            WriteBytes(bytes);
        }
    }

    Archive& Archive::operator<<(bool& value)
    {
        uint8_t encoded = IsSaving() && value ? 1 : 0;
        *this << encoded;
        if (IsLoading())
        {
            if (encoded > 1)
            {
                throw std::runtime_error("Invalid archive boolean.");
            }
            value = encoded != 0;
        }
        return *this;
    }

    Archive& Archive::operator<<(float& value)
    {
        static_assert(sizeof(float) == sizeof(uint32_t) && std::numeric_limits<float>::is_iec559);
        auto bits = IsSaving() ? std::bit_cast<uint32_t>(value) : uint32_t(0);
        *this << bits;
        if (IsLoading())
        {
            value = std::bit_cast<float>(bits);
        }
        return *this;
    }

    Archive& Archive::operator<<(double& value)
    {
        static_assert(sizeof(double) == sizeof(uint64_t) && std::numeric_limits<double>::is_iec559);
        auto bits = IsSaving() ? std::bit_cast<uint64_t>(value) : uint64_t(0);
        *this << bits;
        if (IsLoading())
        {
            value = std::bit_cast<double>(bits);
        }
        return *this;
    }

    Archive& Archive::operator<<(String& value)
    {
        static_assert(sizeof(char16_t) == sizeof(uint16_t));
        uint64_t length = IsSaving() ? value.Length() : 0;
        *this << length;
        if (length > m_options.MaxStringCodeUnits)
        {
            throw std::runtime_error("Archive string exceeds the configured code-unit limit.");
        }

        if (IsSaving())
        {
            if constexpr (std::endian::native == std::endian::little)
            {
                WriteBytes(std::as_bytes(std::span(value.Data(), value.Length())));
            }
            else
            {
                for (const auto character : value.View())
                {
                    auto unit = static_cast<uint16_t>(character);
                    *this << unit;
                }
            }
        }
        else
        {
            const auto remaining = GetRemainingBytes();
            if (remaining && length > *remaining / sizeof(char16_t))
            {
                throw std::runtime_error("Truncated archive string.");
            }
            std::u16string text(static_cast<std::size_t>(length), u'\0');
            if constexpr (std::endian::native == std::endian::little)
            {
                ReadBytes(std::as_writable_bytes(std::span(text.data(), text.size())));
            }
            else
            {
                for (auto& character : text)
                {
                    uint16_t unit = 0;
                    *this << unit;
                    character = static_cast<char16_t>(unit);
                }
            }
            value = String(std::move(text), std::in_place);
        }
        return *this;
    }
}
