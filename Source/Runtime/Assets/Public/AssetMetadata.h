#pragma once

#include "NativeGameApi.h"
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <string_view>

namespace libe
{
    inline constexpr std::string_view kStaticMeshAssetType = "StaticMesh";
    inline constexpr std::string_view kSkeletonAssetType = "Skeleton";
    inline constexpr std::string_view kAnimationClipAssetType = "AnimationClip";
    inline constexpr std::string_view kSkeletalMeshAssetType = "SkeletalMesh";
    inline constexpr std::string_view kShaderAssetType = "Shader";
    inline constexpr std::string_view kMaterialAssetType = "Material";
    inline constexpr std::string_view kDataAssetType = "DataAsset";

    inline constexpr std::string_view kColorTextureAssetType = "ColorTexture";

    struct AssetMetadata
    {
        std::string Guid;
        std::string Type;
        std::map<std::string, std::string, std::less<>> Settings;
    };

    LIBE_GAME_API bool IsAssetGuid(std::string_view guid) noexcept;
    std::filesystem::path GetAssetMetadataPath(const std::filesystem::path& assetPath);
    AssetMetadata LoadAssetMetadata(const std::filesystem::path& assetPath);
}
