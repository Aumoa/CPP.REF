#pragma once

#include "AnimationClip.h"
#include "SkeletalMesh.h"
#include <filesystem>

namespace libe
{
    class AssetRegistry;

    SharedRef<Skeleton> ReadSkeleton(const std::filesystem::path& path, std::string_view guid);
    SharedRef<SkeletalMesh> ReadSkeletalMesh(const std::filesystem::path& path, std::string_view guid,
        const AssetRegistry& assets);
    SharedRef<AnimationClip> ReadAnimationClip(const std::filesystem::path& path, std::string_view guid,
        const AssetRegistry& assets);
}
