#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <string_view>

namespace libe
{
    inline constexpr std::string_view kStaticMeshAssetType = "StaticMesh";

    struct AssetMetadata
    {
        std::string Guid;
        std::string Type;
        std::map<std::string, std::string, std::less<>> Settings;
    };

    std::filesystem::path GetAssetMetadataPath(const std::filesystem::path& assetPath);
    AssetMetadata LoadAssetMetadata(const std::filesystem::path& assetPath);
}
