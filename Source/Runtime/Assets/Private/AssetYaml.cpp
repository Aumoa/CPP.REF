#include "AssetYaml.h"

#include <new>
#include <stdexcept>
#include <yaml.h>

namespace libe
{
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
}
