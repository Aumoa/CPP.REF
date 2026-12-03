#include "Archive.h"
#include "String_.h"
#include <limits>
#include <algorithm>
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

    void Archive::BeginSchema(const ArchiveSchema&)
    {
    }

    bool Archive::UsesFieldNames() const noexcept
    {
        return true;
    }

    bool Archive::BeginSlot(std::size_t index)
    {
        if (m_frames.empty())
        {
            throw std::logic_error("Ordinal archive fields require a declared schema.");
        }
        auto& parent = m_frames.back();
        if (parent.Layout->GetKind() != ArchiveScalar::Record || index != parent.Next || index >= parent.Layout->GetFields().size())
        {
            throw std::runtime_error("Archive field order differs from its declared schema.");
        }
        const auto* child = &parent.Layout->GetFields()[index];
        ++parent.Next;
        if (UsesFieldNames() && !BeginField(child->GetKey()))
        {
            return false;
        }
        m_frames.push_back(Frame
        {
            child,
        });
        return true;
    }

    void Archive::PopSlot() noexcept
    {
        m_frames.pop_back();
        if (UsesFieldNames())
        {
            EndField();
        }
    }

    void Archive::ValidateFrame() const
    {
        const auto& frame = m_frames.back();
        if (frame.Layout->GetKind() == ArchiveScalar::Record ? frame.Next != frame.Layout->GetFields().size() : !frame.Consumed)
        {
            throw std::runtime_error("Archive serialization omitted declared fields or values.");
        }
    }

    void Archive::ValidateValue(ArchiveScalar kind, std::size_t width)
    {
        if (m_frames.empty())
        {
            if (!UsesFieldNames())
            {
                throw std::logic_error("Binary values require a declared schema.");
            }
            return;
        }
        auto& frame = m_frames.back();
        if (frame.Consumed || frame.Layout->GetKind() != kind || frame.Layout->GetWidth() != width)
        {
            throw std::runtime_error("Archive value differs from its declared schema.");
        }
        frame.Consumed = true;
    }

    void Archive::SerializeScalar(ArchiveScalar kind, std::span<std::byte> bytes)
    {
        ValidateValue(kind, bytes.size());
        TransferScalar(kind, bytes);
    }

    void Archive::CopyScalarTo(Archive& destination, const ArchiveSchema& schema)
    {
        const auto kind = schema.GetKind();
        if (kind == ArchiveScalar::String)
        {
            String value;
            *this << value;
            destination << value;
        }
        else if (kind == ArchiveScalar::Boolean)
        {
            bool value = false;
            *this << value;
            destination << value;
        }
        else
        {
            std::array<std::byte, 8> buffer;
            const auto width = schema.GetWidth();
            if ((kind != ArchiveScalar::Unsigned && kind != ArchiveScalar::Signed && kind != ArchiveScalar::Floating) ||
                (width != 1 && width != 2 && width != 4 && width != 8) ||
                (kind == ArchiveScalar::Floating && width < 4))
            {
                throw std::invalid_argument("Invalid archive scalar descriptor.");
            }
            const auto bytes = std::span(buffer).first(width);
            SerializeScalar(kind, bytes);
            destination.SerializeScalar(kind, bytes);
        }
    }

    bool Archive::BeginField(std::string_view)
    {
        return true;
    }

    void Archive::EndField() noexcept
    {
    }

    void Archive::TransferScalar(ArchiveScalar, std::span<std::byte> bytes)
    {
        SerializeBytes(bytes);
    }

    Archive& Archive::operator<<(bool& value)
    {
        uint8_t encoded = IsSaving() && value ? 1 : 0;
        std::array bytes
        {
            static_cast<std::byte>(encoded),
        };
        SerializeScalar(ArchiveScalar::Boolean, bytes);
        encoded = std::to_integer<uint8_t>(bytes[0]);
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
        auto bytes = std::bit_cast<std::array<std::byte, sizeof(bits)>>(bits);
        if constexpr (std::endian::native != std::endian::little)
        {
            std::reverse(bytes.begin(), bytes.end());
        }
        SerializeScalar(ArchiveScalar::Floating, bytes);
        if constexpr (std::endian::native != std::endian::little)
        {
            std::reverse(bytes.begin(), bytes.end());
        }
        bits = std::bit_cast<uint32_t>(bytes);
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
        auto bytes = std::bit_cast<std::array<std::byte, sizeof(bits)>>(bits);
        if constexpr (std::endian::native != std::endian::little)
        {
            std::reverse(bytes.begin(), bytes.end());
        }
        SerializeScalar(ArchiveScalar::Floating, bytes);
        if constexpr (std::endian::native != std::endian::little)
        {
            std::reverse(bytes.begin(), bytes.end());
        }
        bits = std::bit_cast<uint64_t>(bytes);
        if (IsLoading())
        {
            value = std::bit_cast<double>(bits);
        }
        return *this;
    }

    Archive& Archive::operator<<(String& value)
    {
        ValidateValue(ArchiveScalar::String, 0);
        TransferString(value);
        return *this;
    }

    void Archive::TransferString(String& value)
    {
        static_assert(sizeof(char16_t) == sizeof(uint16_t));
        uint64_t length = IsSaving() ? value.Length() : 0;
        std::array<std::byte, sizeof(length)> encodedLength
        {
        };
        if (IsSaving())
        {
            for (std::size_t index = 0; index < encodedLength.size(); ++index)
            {
                encodedLength[index] = static_cast<std::byte>((length >> (index * 8)) & 0xff);
            }
        }
        SerializeBytes(encodedLength);
        if (IsLoading())
        {
            for (std::size_t index = 0; index < encodedLength.size(); ++index)
            {
                length |= uint64_t(std::to_integer<unsigned char>(encodedLength[index])) << (index * 8);
            }
        }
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
                    std::array bytes
                    {
                        static_cast<std::byte>(unit & 0xff),
                        static_cast<std::byte>(unit >> 8),
                    };
                    WriteBytes(bytes);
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
                    std::array<std::byte, 2> bytes;
                    ReadBytes(bytes);
                    unit = static_cast<uint16_t>(std::to_integer<unsigned>(bytes[0]) |
                        (std::to_integer<unsigned>(bytes[1]) << 8));
                    character = static_cast<char16_t>(unit);
                }
            }
            value = String(std::move(text), std::in_place);
        }
    }
}
