#pragma once

#include <concepts>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace libe
{
    namespace detail
    {
        // Parse an entire, locale-independent scalar. Shared by archives, scenes and materials.
        template<class T>
        concept YamlNumber = std::same_as<T, float> || std::same_as<T, double> ||
            std::same_as<T, int64_t> || std::same_as<T, uint64_t>;

        template<YamlNumber T>
        bool TryParseYamlNumber(std::string_view text, T& value);
    }

    enum class YamlKind
    {
        Scalar = 0,
        Mapping = 1,
        Sequence = 2,
    };

    struct YamlNode
    {
        YamlKind Type;
        std::string Text;
        std::vector<YamlNode> Children;
    };

    // Reads one document without custom tags, anchors or aliases.
    YamlNode ParseAssetYaml(std::string_view contents);
    std::string WriteAssetYaml(const YamlNode& document);
    // YAML source or versioned binary package document (LBA1).
    YamlNode ParseAssetDocument(std::string_view contents);
}
