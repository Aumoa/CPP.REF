#include "AssetYaml.h"
#include "PlatformDefines.h"

#include <charconv>
#include <concepts>
#if PLATFORM_IOS
#include <cerrno>
#include <cmath>
#include <memory>
#include <type_traits>
#include <xlocale.h>
#endif
#include <new>
#include <cstdint>
#include <stdexcept>
#include <yaml.h>

namespace libe
{
    namespace detail
    {
        template<YamlNumber T>
        bool TryParseYamlNumber(std::string_view text, T& value)
        {
#if PLATFORM_IOS
            // Floating-point from_chars requires iOS 26. Match its general format on older systems.
            if constexpr (std::floating_point<T>)
            {
                const auto magnitude = text.substr(text.starts_with('-') ? 1 : 0);
                if (magnitude.empty() || text.front() == '+' || text.find_first_of(" \t\n\r\f\v") != text.npos ||
                    magnitude.starts_with("0x") || magnitude.starts_with("0X"))
                {
                    return false;
                }

                const std::string terminated(text);
                static const std::unique_ptr<std::remove_pointer_t<locale_t>, decltype(&freelocale)> locale
                {
                    newlocale(LC_NUMERIC_MASK, "C", nullptr), freelocale,
                };
                if (!locale)
                {
                    throw std::bad_alloc();
                }
                char* end = nullptr;
                errno = 0;
                if constexpr (std::same_as<T, float>)
                {
                    value = strtof_l(terminated.c_str(), &end, locale.get());
                }
                else
                {
                    value = strtod_l(terminated.c_str(), &end, locale.get());
                }
                const bool outOfRange = errno == ERANGE && (value == 0 || !std::isfinite(value));
                return !outOfRange && end == terminated.c_str() + terminated.size();
            }
            else
#endif
            {
                const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
                return error == std::errc() && end == text.data() + text.size();
            }
        }

        template bool TryParseYamlNumber(std::string_view, float&);
        template bool TryParseYamlNumber(std::string_view, double&);
        template bool TryParseYamlNumber(std::string_view, int64_t&);
        template bool TryParseYamlNumber(std::string_view, uint64_t&);
    }

    namespace
    {
        class YamlReader final
        {
        public:
            explicit YamlReader(std::string_view contents)
            {
                if (!yaml_parser_initialize(&m_parser))
                {
                    throw std::bad_alloc();
                }
                yaml_parser_set_encoding(&m_parser, YAML_UTF8_ENCODING);
                yaml_parser_set_input_string(&m_parser,
                    reinterpret_cast<const unsigned char*>(contents.data()), contents.size());
            }

            ~YamlReader()
            {
                yaml_event_delete(&m_event);
                yaml_parser_delete(&m_parser);
            }

            YamlReader(const YamlReader&) = delete;
            YamlReader& operator=(const YamlReader&) = delete;

            YamlNode Read()
            {
                Require(Next(), YAML_STREAM_START_EVENT);
                Require(Next(), YAML_DOCUMENT_START_EVENT);
                Next();
                auto root = ReadNode(0);
                Require(m_event.type, YAML_DOCUMENT_END_EVENT);
                Require(Next(), YAML_STREAM_END_EVENT);
                return root;
            }

        private:
            static void Require(yaml_event_type_t actual, yaml_event_type_t expected)
            {
                if (actual != expected)
                {
                    throw std::runtime_error("Expected exactly one complete asset YAML document.");
                }
            }

            yaml_event_type_t Next()
            {
                yaml_event_delete(&m_event);
                if (!yaml_parser_parse(&m_parser, &m_event))
                {
                    throw std::runtime_error("Invalid asset YAML at line " + std::to_string(m_parser.problem_mark.line + 1) + ".");
                }
                return m_event.type;
            }

            YamlNode ReadNode(unsigned depth)
            {
                constexpr unsigned kMaxDepth = 12;
                if (depth == kMaxDepth)
                {
                    throw std::runtime_error("Asset YAML is nested too deeply.");
                }

                YamlNode node
                {
                    .Type = YamlKind::Scalar,
                    .Text = {},
                    .Children = {},
                };
                if (m_event.type == YAML_SCALAR_EVENT)
                {
                    const auto& scalar = m_event.data.scalar;
                    RequirePlainType(scalar.anchor, scalar.tag);
                    node.Text.assign(reinterpret_cast<const char*>(scalar.value), scalar.length);
                    Next();
                    return node;
                }

                yaml_event_type_t end;
                switch (m_event.type)
                {
                case YAML_MAPPING_START_EVENT:
                    RequirePlainType(m_event.data.mapping_start.anchor, m_event.data.mapping_start.tag);
                    node.Type = YamlKind::Mapping;
                    end = YAML_MAPPING_END_EVENT;
                    break;
                case YAML_SEQUENCE_START_EVENT:
                    RequirePlainType(m_event.data.sequence_start.anchor, m_event.data.sequence_start.tag);
                    node.Type = YamlKind::Sequence;
                    end = YAML_SEQUENCE_END_EVENT;
                    break;
                default:
                    throw std::runtime_error("Expected an asset value. YAML aliases are unsupported.");
                }

                Next();
                while (m_event.type != end)
                {
                    node.Children.push_back(ReadNode(depth + 1));
                }
                Next();
                return node;
            }

            static void RequirePlainType(const yaml_char_t* anchor, const yaml_char_t* tag)
            {
                if (anchor || tag)
                {
                    throw std::runtime_error("YAML anchors and tags are unsupported.");
                }
            }

            yaml_parser_t m_parser;
            yaml_event_t m_event{};
        };
    }

    YamlNode ParseAssetYaml(std::string_view contents)
    {
        return YamlReader(contents).Read();
    }

    std::string WriteAssetYaml(const YamlNode& document)
    {
        std::string output;
        const auto quote = [&](std::string_view text)
        {
            constexpr char kHex[] = "0123456789abcdef";
            output += '"';
            for (const unsigned char character : text)
            {
                if (character == '"' || character == '\\')
                {
                    output += '\\';
                    output += static_cast<char>(character);
                }
                else if (character < 0x20 || character == 0x7f)
                {
                    output += "\\x";
                    output += kHex[character >> 4];
                    output += kHex[character & 15];
                }
                else
                {
                    output += static_cast<char>(character);
                }
            }
            output += '"';
        };
        const auto write = [&](auto&& self, const YamlNode& node) -> void
        {
            if (node.Type == YamlKind::Scalar)
            {
                quote(node.Text);
                return;
            }
            const bool mapping = node.Type == YamlKind::Mapping;
            output += mapping ? '{' : '[';
            for (std::size_t index = 0; index < node.Children.size(); ++index)
            {
                if (index != 0)
                {
                    output += mapping && index % 2 != 0 ? ": " : ", ";
                }
                self(self, node.Children[index]);
            }
            output += mapping ? '}' : ']';
        };
        write(write, document);
        return output;
    }

    YamlNode ParseAssetDocument(std::string_view contents)
    {
        if (!contents.starts_with("LBA1"))
        {
            return ParseAssetYaml(contents);
        }
        if (contents.size() > 32 * 1024 * 1024)
        {
            throw std::runtime_error("Binary asset document exceeds the size limit.");
        }
        std::size_t position = 4;
        const auto read = [&](unsigned count)
        {
            if (count > contents.size() - position)
            {
                throw std::runtime_error("Truncated binary asset document.");
            }
            uint32_t value = 0;
            for (unsigned index = 0; index < count; ++index)
            {
                value |= uint32_t(static_cast<unsigned char>(contents[position++])) << (index * 8);
            }
            return value;
        };
        const auto node = [&](auto&& self, unsigned depth) -> YamlNode
        {
            if (depth == 12)
            {
                throw std::runtime_error("Binary asset document is nested too deeply.");
            }
            const auto tag = read(1);
            const auto count = read(4);
            if (tag > 2 || count > contents.size() - position)
            {
                throw std::runtime_error("Invalid binary asset document record.");
            }
            YamlNode result
            {
                .Type = static_cast<YamlKind>(tag),
                .Text = {},
                .Children = {},
            };
            if (tag == 0)
            {
                result.Text = contents.substr(position, count);
                position += count;
            }
            else
            {
                if (tag == 1 && count % 2 != 0)
                {
                    throw std::runtime_error("Invalid binary asset mapping.");
                }
                if (count > (contents.size() - position) / 5)
                {
                    throw std::runtime_error("Truncated binary asset children.");
                }
                for (uint32_t index = 0; index < count; ++index)
                {
                    result.Children.push_back(self(self, depth + 1));
                }
            }
            return result;
        };
        auto document = node(node, 0);
        if (position != contents.size())
        {
            throw std::runtime_error("Trailing binary asset data.");
        }
        return document;
    }

}
