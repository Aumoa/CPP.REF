#include "YamlSerializer.h"
#include <bit>
#include <charconv>
#include <stdexcept>

namespace libe
{
    namespace
    {
        YamlNode Mapping()
        {
            return YamlNode
            {
                .Type = YamlKind::Mapping,
                .Text = {},
                .Children = {},
            };
        }

        YamlNode Scalar(std::string text)
        {
            return YamlNode
            {
                .Type = YamlKind::Scalar,
                .Text = std::move(text),
                .Children = {},
            };
        }

        template<class T>
        std::string Format(T value)
        {
            char text[128];
            const auto [end, error] = std::to_chars(text, text + sizeof(text), value);
            if (error != std::errc())
            {
                throw std::runtime_error("Cannot format archive scalar.");
            }
            return std::string(text, end);
        }

        template<class T>
        T Parse(std::string_view text)
        {
            T value;
            const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
            if (error != std::errc() || end != text.data() + text.size())
            {
                throw std::runtime_error("Invalid YAML archive scalar.");
            }
            return value;
        }

        void AppendUtf8(std::string& text, uint32_t point)
        {
            if (point < 0x80)
            {
                text += static_cast<char>(point);
            }
            else
            {
                const unsigned count = point < 0x800 ? 2 : point < 0x10000 ? 3 : 4;
                text += static_cast<char>((0xffu << (8 - count)) | (point >> ((count - 1) * 6)));
                for (unsigned part = count - 1; part > 0; --part)
                {
                    text += static_cast<char>(0x80 | ((point >> ((part - 1) * 6)) & 0x3f));
                }
            }
        }
    }

    YamlSerializerState::YamlSerializerState(ArchiveMode mode)
        : m_mode(mode), m_document(Mapping()), m_stack(1, &m_document)
    {
    }

    YamlSerializerState::YamlSerializerState(const YamlNode& document)
        : m_mode(ArchiveMode::Loading), m_document(document), m_stack(1, &m_document)
    {
    }

    YamlSerializerState::YamlSerializerState(std::string_view text)
        : YamlSerializerState(ParseAssetYaml(text))
    {
    }

    std::size_t YamlSerializerState::GetPosition() const noexcept
    {
        return m_values;
    }

    const YamlNode& YamlSerializerState::GetDocument() const noexcept
    {
        return m_document;
    }

    std::string YamlSerializerState::GetText() const
    {
        return WriteAssetYaml(m_document);
    }

    bool YamlSerializerState::BeginField(std::string_view name, std::string_view formerName)
    {
        auto& parent = *m_stack.back();
        if (parent.Type != YamlKind::Mapping)
        {
            throw std::runtime_error("Expected a YAML archive mapping.");
        }
        if (parent.Children.size() % 2 != 0)
        {
            throw std::runtime_error("Invalid YAML archive mapping.");
        }
        YamlNode* found = nullptr;
        for (std::size_t index = 0; index < parent.Children.size(); index += 2)
        {
            if (parent.Children[index].Type != YamlKind::Scalar)
            {
                throw std::runtime_error("YAML archive keys must be scalar names.");
            }
            const auto& key = parent.Children[index].Text;
            if (key == name || (m_mode == ArchiveMode::Loading && !formerName.empty() && key == formerName))
            {
                if (found != nullptr || m_mode == ArchiveMode::Saving)
                {
                    throw std::runtime_error("Duplicate YAML archive field.");
                }
                found = &parent.Children[index + 1];
            }
        }
        if (found == nullptr && m_mode == ArchiveMode::Saving)
        {
            parent.Children.push_back(Scalar(std::string(name)));
            parent.Children.push_back(Mapping());
            found = &parent.Children.back();
        }
        if (found == nullptr)
        {
            return false;
        }
        m_stack.push_back(found);
        return true;
    }

    void YamlSerializerState::EndField() noexcept
    {
        m_stack.pop_back();
    }

    void YamlSerializerState::TransferScalar(ArchiveScalar kind, std::span<std::byte> bytes)
    {
        auto& node = *m_stack.back();
        const unsigned width = static_cast<unsigned>(bytes.size() * 8);
        uint64_t bits = 0;
        if (m_mode == ArchiveMode::Saving)
        {
            for (std::size_t index = 0; index < bytes.size(); ++index)
            {
                bits |= uint64_t(std::to_integer<unsigned char>(bytes[index])) << (index * 8);
            }
            std::string text;
            switch (kind)
            {
            case ArchiveScalar::Boolean:
                text = bits ? "true" : "false";
                break;
            case ArchiveScalar::Floating:
                text = width == 32 ? Format(std::bit_cast<float>(static_cast<uint32_t>(bits))) : Format(std::bit_cast<double>(bits));
                break;
            case ArchiveScalar::Signed:
                if (width < 64 && (bits & (uint64_t(1) << (width - 1))))
                {
                    bits |= ~((uint64_t(1) << width) - 1);
                }
                text = Format(std::bit_cast<int64_t>(bits));
                break;
            default:
                text = Format(bits);
                break;
            }
            node = Scalar(std::move(text));
        }
        else
        {
            if (node.Type != YamlKind::Scalar)
            {
                throw std::runtime_error("Expected a YAML archive scalar.");
            }
            switch (kind)
            {
            case ArchiveScalar::Boolean:
                if (node.Text != "true" && node.Text != "false")
                {
                    throw std::runtime_error("Invalid YAML archive boolean.");
                }
                bits = node.Text == "true" ? 1 : 0;
                break;
            case ArchiveScalar::Floating:
                bits = width == 32 ? std::bit_cast<uint32_t>(Parse<float>(node.Text)) : std::bit_cast<uint64_t>(Parse<double>(node.Text));
                break;
            case ArchiveScalar::Signed:
            {
                const auto value = Parse<int64_t>(node.Text);
                if (width < 64 && (value < -(int64_t(1) << (width - 1)) || value >= (int64_t(1) << (width - 1))))
                {
                    throw std::runtime_error("YAML archive integer is out of range.");
                }
                bits = std::bit_cast<uint64_t>(value);
                break;
            }
            default:
                bits = Parse<uint64_t>(node.Text);
                if (width < 64 && bits >= (uint64_t(1) << width))
                {
                    throw std::runtime_error("YAML archive integer is out of range.");
                }
                break;
            }
            for (std::size_t index = 0; index < bytes.size(); ++index)
            {
                bytes[index] = static_cast<std::byte>((bits >> (index * 8)) & 0xff);
            }
        }
        ++m_values;
    }

    void YamlSerializerState::TransferString(String& value)
    {
        auto& node = *m_stack.back();
        const auto maxUnits = m_options.MaxStringCodeUnits;
        if (m_mode == ArchiveMode::Saving)
        {
            if (value.Length() > maxUnits)
            {
                throw std::runtime_error("YAML archive string exceeds the limit.");
            }
            std::string text;
            bool unpaired = false;
            for (std::size_t index = 0; index < value.Length(); ++index)
            {
                uint32_t point = value.Data()[index];
                if (point >= 0xd800 && point <= 0xdbff && index + 1 < value.Length() &&
                    value.Data()[index + 1] >= 0xdc00 && value.Data()[index + 1] <= 0xdfff)
                {
                    point = 0x10000 + ((point - 0xd800) << 10) + (value.Data()[++index] - 0xdc00);
                }
                else if (point >= 0xd800 && point <= 0xdfff)
                {
                    unpaired = true;
                    break;
                }
                AppendUtf8(text, point);
            }
            if (unpaired)
            {
                text.clear();
                constexpr char kHex[] = "0123456789abcdef";
                for (const auto unit : value.View())
                {
                    for (int shift = 12; shift >= 0; shift -= 4)
                    {
                        text += kHex[(unit >> shift) & 15];
                    }
                }
                node = Mapping();
                node.Children.push_back(Scalar("$utf16"));
                node.Children.push_back(Scalar(std::move(text)));
            }
            else
            {
                node = Scalar(std::move(text));
            }
        }
        else
        {
            std::u16string text;
            if (node.Type == YamlKind::Mapping && node.Children.size() == 2 &&
                node.Children[0].Text == "$utf16" && node.Children[1].Type == YamlKind::Scalar)
            {
                const auto& hex = node.Children[1].Text;
                if (hex.size() % 4 != 0 || hex.size() / 4 > maxUnits)
                {
                    throw std::runtime_error("Invalid UTF-16 archive string.");
                }
                for (std::size_t index = 0; index < hex.size(); index += 4)
                {
                    uint16_t unit;
                    const auto [end, error] = std::from_chars(hex.data() + index, hex.data() + index + 4, unit, 16);
                    if (error != std::errc() || end != hex.data() + index + 4)
                    {
                        throw std::runtime_error("Invalid UTF-16 archive code unit.");
                    }
                    text += static_cast<char16_t>(unit);
                }
            }
            else if (node.Type == YamlKind::Scalar)
            {
                // Also validate binary-document scalars before decoding their UTF-8.
                for (std::size_t index = 0; index < node.Text.size();)
                {
                    const auto first = static_cast<unsigned char>(node.Text[index++]);
                    if (first >= 0x80 && (first < 0xc2 || first > 0xf4))
                    {
                        throw std::runtime_error("Invalid UTF-8 archive string.");
                    }
                    const unsigned count = first < 0x80 ? 0 : first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
                    auto point = uint32_t(count == 0 ? first : first & (0x7f >> (count + 1)));
                    if (index + count > node.Text.size())
                    {
                        throw std::runtime_error("Truncated UTF-8 archive string.");
                    }
                    for (unsigned part = 0; part < count; ++part)
                    {
                        const auto next = static_cast<unsigned char>(node.Text[index++]);
                        if ((next & 0xc0) != 0x80)
                        {
                            throw std::runtime_error("Invalid UTF-8 archive continuation.");
                        }
                        point = (point << 6) | (next & 0x3f);
                    }
                    if ((count == 1 && point < 0x80) || (count == 2 && point < 0x800) ||
                        (count == 3 && point < 0x10000) || point > 0x10ffff ||
                        (point >= 0xd800 && point <= 0xdfff))
                    {
                        throw std::runtime_error("Invalid UTF-8 archive scalar value.");
                    }
                    if (point >= 0x10000)
                    {
                        point -= 0x10000;
                        text += static_cast<char16_t>(0xd800 + (point >> 10));
                        text += static_cast<char16_t>(0xdc00 + (point & 0x3ff));
                    }
                    else
                    {
                        text += static_cast<char16_t>(point);
                    }
                    if (text.size() > maxUnits)
                    {
                        throw std::runtime_error("YAML archive string exceeds the limit.");
                    }
                }
            }
            else
            {
                throw std::runtime_error("Expected a YAML archive string.");
            }
            value = String(std::u16string_view(text));
        }
        ++m_values;
    }

    void YamlSerializerState::ReadBytes(std::span<std::byte>)
    {
        throw std::logic_error("Use named typed fields with YAML archives.");
    }

    void YamlSerializerState::WriteBytes(std::span<const std::byte>)
    {
        throw std::logic_error("Use named typed fields with YAML archives.");
    }
}
