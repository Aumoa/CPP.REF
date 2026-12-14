#include "AssetRegistry.h"
#include "AssetMetadata.h"
#include "SkeletalAssetFile.h"
#include "StaticMeshFile.h"
#include "SurfaceAssets.h"

#include <set>
#include <stdexcept>
#include <utility>

namespace libe
{
    namespace
    {
        namespace fs = std::filesystem;

        std::string DescribePath(const fs::path& path)
        {
            const auto utf8 = path.u8string();
            return std::string(utf8.begin(), utf8.end());
        }

        void CollectAssetPaths(const fs::path& root, std::set<fs::path>& paths, std::vector<std::string>& issues)
        {
            std::error_code error;
            const auto directory = fs::canonical(root, error);
            if (error == std::errc::no_such_file_or_directory)
            {
                return;
            }
            if (error)
            {
                issues.push_back("Cannot open asset root '" + DescribePath(root) + "': " + error.message());
                return;
            }

            fs::recursive_directory_iterator entry(directory, error);
            const fs::recursive_directory_iterator end;
            while (!error && entry != end)
            {
                const auto& path = entry->path();
                std::error_code entryError;
                const auto status = entry->symlink_status(entryError);
                if (fs::is_directory(status))
                {
                    // A junction can be reported as a directory on Windows.
                    if (fs::canonical(path, entryError) != path)
                    {
                        entry.disable_recursion_pending();
                    }
                }
                else if (fs::is_regular_file(status) && path.extension() == ".libeasset")
                {
                    paths.insert(path);
                }
                if (entryError)
                {
                    issues.push_back("Cannot inspect asset entry '" + DescribePath(path) + "': " + entryError.message());
                }
                entry.increment(error);
            }
            if (error)
            {
                issues.push_back("Cannot finish scanning asset root '" + DescribePath(directory) + "': " + error.message());
            }
        }
    }

    AssetRegistry::AssetRegistry(std::vector<std::filesystem::path> roots, std::filesystem::path compiledShaders)
        : m_roots(std::move(roots)), m_compiledShaders(std::move(compiledShaders))
    {
    }

    std::vector<std::string> AssetRegistry::Refresh()
    {
        std::set<std::filesystem::path> assetPaths;
        std::vector<std::string> issues;
        for (const auto& root : m_roots)
        {
            CollectAssetPaths(root, assetPaths, issues);
        }

        decltype(m_paths) paths;
        for (const auto& path : assetPaths)
        {
            try
            {
                if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(GetAssetMetadataPath(path))))
                {
                    issues.push_back("Missing regular metadata file for asset '" + DescribePath(path) + "'.");
                    continue;
                }

                auto metadata = LoadAssetMetadata(path);
                const auto [entry, added] = paths.try_emplace(std::move(metadata.Guid), path);
                if (!added)
                {
                    const auto other = entry->second.empty() ? std::string() : " and '" + DescribePath(entry->second) + "'";
                    issues.push_back("Duplicate asset GUID '" + entry->first + "' at '" + DescribePath(path) + "'" + other + ".");
                    entry->second.clear();
                }
            }
            catch (const std::runtime_error& error)
            {
                issues.push_back(error.what());
            }
        }
        m_paths = std::move(paths);
        m_shaders.clear();
        m_colorTextures.clear();
        m_skeletalMeshes.clear();
        m_animationClips.clear();
        m_skeletons.clear();
        return issues;
    }

    std::optional<std::filesystem::path> AssetRegistry::FindPath(std::string_view guid) const
    {
        const auto entry = m_paths.find(guid);
        if (entry == m_paths.end() || entry->second.empty())
        {
            return std::nullopt;
        }
        return entry->second;
    }

    SharedRef<StaticMesh> AssetRegistry::LoadStaticMesh(std::string_view guid) const
    {
        const auto path = FindPath(guid);
        if (!path)
        {
            throw std::runtime_error("Asset GUID '" + std::string(guid) + "' is missing or ambiguous.");
        }

        auto asset = libe::LoadStaticMesh(*path);
        if (asset->GetGuid() != guid)
        {
            throw std::runtime_error("Asset GUID changed at '" + DescribePath(*path) + "'. Refresh the asset registry.");
        }
        return asset;
    }

    std::vector<std::string> AssetRegistry::FindAssets(std::string_view type) const
    {
        std::vector<std::string> result;
        for (const auto& [guid, path] : m_paths)
        {
            if (!path.empty() && LoadAssetMetadata(path).Type == type)
            {
                result.push_back(guid);
            }
        }
        return result;
    }

    SharedRef<Skeleton> AssetRegistry::LoadSkeleton(std::string_view guid) const
    {
        if (const auto cached = m_skeletons.find(guid); cached != m_skeletons.end())
        {
            if (const auto skeleton = cached->second.Lock())
            {
                return skeleton.AsRef();
            }
        }
        auto skeleton = ReadSkeleton(Resolve(guid, kSkeletonAssetType), guid);
        m_skeletons.insert_or_assign(std::string(guid), WeakPtr<Skeleton>(skeleton));
        return skeleton;
    }

    SharedRef<SkeletalMesh> AssetRegistry::LoadSkeletalMesh(std::string_view guid) const
    {
        if (const auto cached = m_skeletalMeshes.find(guid); cached != m_skeletalMeshes.end())
        {
            if (const auto mesh = cached->second.Lock())
            {
                return mesh.AsRef();
            }
        }
        auto mesh = ReadSkeletalMesh(Resolve(guid, kSkeletalMeshAssetType), guid, *this);
        m_skeletalMeshes.insert_or_assign(std::string(guid), WeakPtr<SkeletalMesh>(mesh));
        return mesh;
    }

    SharedRef<AnimationClip> AssetRegistry::LoadAnimationClip(std::string_view guid) const
    {
        if (const auto cached = m_animationClips.find(guid); cached != m_animationClips.end())
        {
            if (const auto clip = cached->second.Lock())
            {
                return clip.AsRef();
            }
        }
        auto clip = ReadAnimationClip(Resolve(guid, kAnimationClipAssetType), guid, *this);
        m_animationClips.insert_or_assign(std::string(guid), WeakPtr<AnimationClip>(clip));
        return clip;
    }

    std::filesystem::path AssetRegistry::Resolve(std::string_view guid, std::string_view type) const
    {
        const auto path = FindPath(guid);
        if (!path)
        {
            throw std::runtime_error("Asset GUID '" + std::string(guid) + "' is missing or ambiguous.");
        }
        const auto metadata = LoadAssetMetadata(*path);
        if (metadata.Guid != guid || metadata.Type != type)
        {
            throw std::runtime_error("Expected " + std::string(type) + " with GUID '" + std::string(guid) +
                "' at '" + DescribePath(*path) + "'.");
        }
        return *path;
    }

    SharedRef<Shader> AssetRegistry::LoadShader(std::string_view guid) const
    {
        if (const auto cached = m_shaders.find(guid); cached != m_shaders.end())
        {
            if (const auto shader = cached->second.Lock())
            {
                return shader.AsRef();
            }
        }
        (void)Resolve(guid, kShaderAssetType);
        if (m_compiledShaders.empty())
        {
            throw std::runtime_error("No compiled Shader directory is configured for this asset registry.");
        }

        auto shader = LoadCompiledSurfaceShader(m_compiledShaders / (std::string(guid) + ".bin"), std::string(guid));
        m_shaders.insert_or_assign(std::string(guid), WeakPtr<Shader>(shader));
        return shader;
    }

    std::shared_ptr<const ColorTexture> AssetRegistry::LoadColorTexture(std::string_view guid) const
    {
        const auto path = Resolve(guid, kColorTextureAssetType);
        if (const auto cached = m_colorTextures.find(guid); cached != m_colorTextures.end())
        {
            if (auto texture = cached->second.lock())
            {
                return texture;
            }
        }

        auto texture = std::make_shared<const ColorTexture>(ColorTexture
        {
            .Guid = std::string(guid),
            .Pixels = Image::Load(path),
        });
        m_colorTextures.insert_or_assign(texture->Guid, texture);
        return texture;
    }

    DataAsset AssetRegistry::LoadDataAsset(std::string_view guid) const
    {
        return DataAsset::Load(Resolve(guid, kDataAssetType));
    }

    SharedRef<Material> AssetRegistry::LoadMaterial(std::string_view guid) const
    {
        const auto path = Resolve(guid, kMaterialAssetType);
        if (const auto cached = m_materials.find(guid); cached != m_materials.end())
        {
            if (const auto material = cached->second.Lock())
            {
                return material.AsRef();
            }
        }
        auto material = LoadSurfaceMaterial(path, std::string(guid), *this);
        m_materials.insert_or_assign(std::string(guid), WeakPtr<Material>(material));
        return material;
    }
}
