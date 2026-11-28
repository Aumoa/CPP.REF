#include "AssetMetadata.h"

#include <fstream>
#include <new>
#include <stdexcept>
#include <utility>
#include <yaml.h>

namespace libe
{
    namespace
    {
        constexpr auto kMaxMetadataBytes = 64 * 1024;

        std::runtime_error MetadataError(const std::filesystem::path& path, std::string_view reason)
        {
            const auto utf8Path = path.u8string();
            return std::runtime_error("Asset metadata '" + std::string(utf8Path.begin(), utf8Path.end()) +
                "': " + std::string(reason));
        }

        class MetadataYamlReader
        {
        public:
            MetadataYamlReader(const std::filesystem::path& path, std::string_view contents)
                : m_path(path)
            {
                if (!yaml_parser_initialize(&m_parser))
                {
                    throw std::bad_alloc();
                }
                yaml_parser_set_encoding(&m_parser, YAML_UTF8_ENCODING);
                yaml_parser_set_input_string(&m_parser,
                    reinterpret_cast<const unsigned char*>(contents.data()), contents.size());
            }

            MetadataYamlReader(const MetadataYamlReader&) = delete;
            MetadataYamlReader& operator=(const MetadataYamlReader&) = delete;

            ~MetadataYamlReader()
            {
                yaml_event_delete(&m_event);
                yaml_parser_delete(&m_parser);
            }

            void Advance()
            {
                yaml_event_delete(&m_event);
                if (!yaml_parser_parse(&m_parser, &m_event))
                {
                    throw MetadataError(m_path, "YAML line " + std::to_string(m_parser.problem_mark.line + 1) +
                        ": " + (m_parser.problem ? m_parser.problem : "could not parse YAML."));
                }
                if ((m_event.type == YAML_SCALAR_EVENT && (m_event.data.scalar.tag || m_event.data.scalar.anchor)) ||
                    (m_event.type == YAML_MAPPING_START_EVENT &&
                        (m_event.data.mapping_start.tag || m_event.data.mapping_start.anchor)) ||
                    m_event.type == YAML_ALIAS_EVENT)
                {
                    throw MetadataError(m_path, "YAML tags, anchors and aliases are unsupported in asset metadata.");
                }
            }

            yaml_event_type_t GetType() const noexcept
            {
                return m_event.type;
            }

            void Require(yaml_event_type_t type, const char* reason) const
            {
                if (GetType() != type)
                {
                    throw MetadataError(m_path, reason);
                }
            }

            std::string ReadScalar(const char* reason)
            {
                Require(YAML_SCALAR_EVENT, reason);
                std::string value(reinterpret_cast<const char*>(m_event.data.scalar.value), m_event.data.scalar.length);
                Advance();
                return value;
            }

        private:
            const std::filesystem::path& m_path;
            yaml_parser_t m_parser{};
            yaml_event_t m_event{};
        };

        bool IsGuid(std::string_view guid) noexcept
        {
            if (guid.size() != 36 || guid == "00000000-0000-0000-0000-000000000000")
            {
                return false;
            }

            for (std::size_t index = 0; index < guid.size(); ++index)
            {
                const auto character = guid[index];
                if (index == 8 || index == 13 || index == 18 || index == 23)
                {
                    if (character != '-')
                    {
                        return false;
                    }
                }
                else if (!((character >= '0' && character <= '9') || (character >= 'a' && character <= 'f')))
                {
                    return false;
                }
            }
            return true;
        }
    }

    std::filesystem::path GetAssetMetadataPath(const std::filesystem::path& assetPath)
    {
        auto path = assetPath;
        path += ".meta";
        return path;
    }

    AssetMetadata LoadAssetMetadata(const std::filesystem::path& assetPath)
    {
        const auto path = GetAssetMetadataPath(assetPath);
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        if (!file)
        {
            throw MetadataError(path, "could not open the metadata file.");
        }
        const auto size = static_cast<std::streamoff>(file.tellg());
        if (size < 1 || size > kMaxMetadataBytes)
        {
            throw MetadataError(path, "file size is outside the supported range.");
        }

        std::string contents(static_cast<std::size_t>(size), '\0');
        file.seekg(0);
        if (!file.read(contents.data(), size) || contents.contains('\0'))
        {
            throw MetadataError(path, "could not read a text metadata file.");
        }

        MetadataYamlReader reader(path, contents);
        reader.Advance(); // Stream start.
        reader.Advance();
        reader.Require(YAML_DOCUMENT_START_EVENT, "expected a YAML document.");
        reader.Advance();
        reader.Require(YAML_MAPPING_START_EVENT, "expected a metadata mapping.");
        reader.Advance();

        std::map<std::string, std::string, std::less<>> fields;
        AssetMetadata metadata;
        bool hasSettings = false;
        while (reader.GetType() != YAML_MAPPING_END_EVENT)
        {
            const auto key = reader.ReadScalar("expected a scalar metadata field name.");
            if (key == "settings")
            {
                if (hasSettings)
                {
                    throw MetadataError(path, "duplicate settings field.");
                }
                hasSettings = true;
                reader.Require(YAML_MAPPING_START_EVENT, "expected a settings mapping.");
                reader.Advance();
                while (reader.GetType() != YAML_MAPPING_END_EVENT)
                {
                    auto name = reader.ReadScalar("expected a scalar setting name.");
                    auto value = reader.ReadScalar("expected a scalar setting value.");
                    if (name.empty() || !metadata.Settings.try_emplace(std::move(name), std::move(value)).second)
                    {
                        throw MetadataError(path, "empty or duplicate setting name.");
                    }
                }
                reader.Advance();
            }
            else
            {
                if (key != "version" && key != "guid" && key != "type")
                {
                    throw MetadataError(path, "unknown field '" + key + "'.");
                }
                if (!fields.try_emplace(key, reader.ReadScalar("expected a scalar metadata value.")).second)
                {
                    throw MetadataError(path, "duplicate field '" + key + "'.");
                }
            }
        }
        reader.Advance();
        reader.Require(YAML_DOCUMENT_END_EVENT, "expected the end of the metadata document.");
        reader.Advance();
        reader.Require(YAML_STREAM_END_EVENT, "expected a single metadata document.");

        if (fields["version"] != "1" || !IsGuid(fields["guid"]) || fields["type"].empty())
        {
            throw MetadataError(path, "expected version 1, a GUID and an asset type.");
        }
        metadata.Guid = std::move(fields["guid"]);
        metadata.Type = std::move(fields["type"]);
        return metadata;
    }
}
