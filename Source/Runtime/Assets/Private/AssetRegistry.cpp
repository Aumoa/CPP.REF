#include "AssetRegistry.h"
#include "AssetMetadata.h"
#include "StaticMeshFile.h"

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

    AssetRegistry::AssetRegistry(std::vector<std::filesystem::path> roots)
        : m_roots(std::move(roots))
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

    SharedRef<StaticMeshAsset> AssetRegistry::LoadStaticMesh(std::string_view guid) const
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
}
