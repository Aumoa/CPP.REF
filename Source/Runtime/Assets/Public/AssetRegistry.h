#pragma once

#include "SharedRef.h"
#include "StaticMeshAsset.h"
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
    class AssetRegistry
    {
    public:
        explicit AssetRegistry(std::vector<std::filesystem::path> roots);

        std::vector<std::string> Refresh();
        std::optional<std::filesystem::path> FindPath(std::string_view guid) const;
        SharedRef<StaticMeshAsset> LoadStaticMesh(std::string_view guid) const;

    private:
        std::vector<std::filesystem::path> m_roots;
        // An empty path marks an ambiguous GUID.
        std::map<std::string, std::filesystem::path, std::less<>> m_paths;
    };
}
