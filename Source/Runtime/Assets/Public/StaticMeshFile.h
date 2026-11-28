#pragma once

#include "SharedRef.h"
#include "StaticMeshAsset.h"
#include <filesystem>

namespace libe
{
    // Writes only the mesh payload. Keep its companion metadata across replacements.
    // The parent directory must already exist.
    void SaveStaticMesh(const std::filesystem::path& path, const StaticMeshAsset& mesh);

    // Requires a StaticMesh metadata sidecar. File and format errors include the affected path.
    SharedRef<StaticMeshAsset> LoadStaticMesh(const std::filesystem::path& path);
}
