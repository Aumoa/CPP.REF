#include "DataAsset.h"
#include "AssetRegistry.h"
#include "YamlSerializer.h"

#include <fstream>
#include <stdexcept>
#include <utility>

namespace libe
{
    namespace
    {
        constexpr std::size_t kMaxDataAssetBytes = 1024 * 1024;

        const YamlNode& Field(const YamlNode& document, std::string_view name, YamlKind kind)
        {
            for (std::size_t index = 0; index < document.Children.size(); index += 2)
            {
                const auto& key = document.Children[index];
                const auto& value = document.Children[index + 1];
                if (key.Type == YamlKind::Scalar && key.Text == name && value.Type == kind)
                {
                    return value;
                }
            }
            throw std::runtime_error("Invalid data asset field '" + std::string(name) + "'.");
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
    }

    DataAsset::DataAsset(std::string schema, YamlNode properties)
        : m_schema(std::move(schema)), m_properties(std::move(properties))
    {
    }

    DataAsset DataAsset::Load(const std::filesystem::path& path)
    {
        try
        {
            std::ifstream file(path, std::ios::binary | std::ios::ate);
            const auto size = static_cast<std::streamoff>(file.tellg());
            if (size <= 0 || size > static_cast<std::streamoff>(kMaxDataAssetBytes))
            {
                throw std::runtime_error("Expected a nonempty data asset of at most 1 MiB.");
            }
            std::string bytes(static_cast<std::size_t>(size), '\0');
            file.seekg(0);
            if (!file.read(bytes.data(), size))
            {
                throw std::runtime_error("Could not read data asset.");
            }

            const auto document = ParseAssetYaml(bytes);
            if (document.Type != YamlKind::Mapping || document.Children.size() != 6 ||
                Field(document, "version", YamlKind::Scalar).Text != "1")
            {
                throw std::runtime_error("Expected a version 1 data asset with schema and properties.");
            }
            const auto& schema = Field(document, "schema", YamlKind::Scalar).Text;
            if (schema.empty())
            {
                throw std::runtime_error("Expected a named data asset schema.");
            }
            return DataAsset(schema, Field(document, "properties", YamlKind::Mapping));
        }
        catch (const std::runtime_error& error)
        {
            const auto utf8 = path.u8string();
            throw std::runtime_error(std::string(utf8.begin(), utf8.end()) + ": " + error.what());
        }
    }

    std::string DataAsset::ToYaml() const
    {
        auto text = WriteAssetYaml(YamlNode
        {
            .Type = YamlKind::Mapping,
            .Text = {},
            .Children =
            {
                Scalar("version"), Scalar("1"),
                Scalar("schema"), Scalar(m_schema),
                Scalar("properties"), m_properties,
            },
        });
        if (text.size() > kMaxDataAssetBytes)
        {
            throw std::runtime_error("Data asset exceeds the 1 MiB size limit.");
        }
        return text;
    }

    DataAsset DataAsset::WriteValues(std::string_view schema, const std::function<void(Archive&)>& serialize)
    {
        YamlWriter writer;
        serialize(writer);
        return DataAsset(std::string(schema), writer.GetSerializer().GetDocument());
    }

    void DataAsset::ReadValues(std::string_view schema, const AssetRegistry* assets,
        const std::function<void(Archive&)>& serialize) const
    {
        if (schema != m_schema)
        {
            throw std::runtime_error("Expected data asset schema '" + std::string(schema) + "', got '" + m_schema + "'.");
        }
        YamlReader reader(m_properties);
        reader.SetReadContext(assets);
        serialize(reader);
    }
}
