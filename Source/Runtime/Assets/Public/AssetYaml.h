#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace libe
{
    enum class YamlKind
    {
        Scalar,
        Mapping,
        Sequence,
    };

    struct YamlNode
    {
        YamlKind Type;
        std::string Text;
        std::vector<YamlNode> Children;
    };

    // Reads one document without custom tags, anchors or aliases.
    YamlNode ParseAssetYaml(std::string_view contents);
}
