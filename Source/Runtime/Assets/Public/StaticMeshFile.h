#pragma once

#include "SharedRef.h"
#include "StaticMeshAsset.h"
#include <filesystem>

namespace libe
{
    // File and format errors throw with the affected path. Saving replaces the file only
    // after the complete asset has been written. The parent directory must already exist.
    void SaveStaticMesh(const std::filesystem::path& path, const StaticMeshAsset& mesh);
    SharedRef<StaticMeshAsset> LoadStaticMesh(const std::filesystem::path& path);
}
