#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace libe
{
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
