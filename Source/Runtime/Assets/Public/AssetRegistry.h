#pragma once

#include "NativeGameApi.h"
#include "AnimationClip.h"
#include "DataAsset.h"
#include "SharedRef.h"
#include "StaticMesh.h"
#include "Material.h"
#include "SkeletalMesh.h"
#include "WeakPtr.h"
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace libe
{
    // The registry indexes the supplied asset roots. Refresh on the owning thread after
    // files change. Missing roots are allowed, and duplicate GUIDs cannot be resolved.
    // Live Materials are shared per GUID in this registry. Refresh reindexes paths;
    // it does not replace their in-memory values or discard unsaved editor changes.
    LIBE_BEGIN_HOST_API
    class ASSETS_API AssetRegistry
    {
    public:
        explicit AssetRegistry(std::vector<std::filesystem::path> roots, std::filesystem::path compiledShaders = {});

        std::vector<std::string> Refresh();
        std::optional<std::filesystem::path> FindPath(std::string_view guid) const;
        std::vector<std::string> FindAssets(std::string_view type) const;
        SharedRef<StaticMesh> LoadStaticMesh(std::string_view guid) const;
        SharedRef<Skeleton> LoadSkeleton(std::string_view guid) const;
        SharedRef<SkeletalMesh> LoadSkeletalMesh(std::string_view guid) const;
        SharedRef<AnimationClip> LoadAnimationClip(std::string_view guid) const;
        SharedRef<Shader> LoadShader(std::string_view guid) const;
        SharedRef<Material> LoadMaterial(std::string_view guid) const;
        DataAsset LoadDataAsset(std::string_view guid) const;
        std::shared_ptr<const ColorTexture> LoadColorTexture(std::string_view guid) const;

    private:
        std::filesystem::path Resolve(std::string_view guid, std::string_view type) const;

        std::vector<std::filesystem::path> m_roots;
        std::filesystem::path m_compiledShaders;
        mutable std::map<std::string, WeakPtr<Shader>, std::less<>> m_shaders;
        mutable std::map<std::string, WeakPtr<Material>, std::less<>> m_materials;
        mutable std::map<std::string, std::weak_ptr<const ColorTexture>, std::less<>> m_colorTextures;
        mutable std::map<std::string, WeakPtr<Skeleton>, std::less<>> m_skeletons;
        mutable std::map<std::string, WeakPtr<SkeletalMesh>, std::less<>> m_skeletalMeshes;
        mutable std::map<std::string, WeakPtr<AnimationClip>, std::less<>> m_animationClips;
        // An empty path marks an ambiguous GUID.
        std::map<std::string, std::filesystem::path, std::less<>> m_paths;
    };
    LIBE_END_HOST_API
}
