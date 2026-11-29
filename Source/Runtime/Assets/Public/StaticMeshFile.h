#pragma once

#include "SharedRef.h"
#include "StaticMesh.h"
#include <filesystem>

namespace libe
{
    // Writes only the mesh payload. Keep its companion metadata across replacements.
    // The parent directory must already exist.
    void SaveStaticMesh(const std::filesystem::path& path, const StaticMesh& mesh);

    // Requires a StaticMesh metadata sidecar. File and format errors include the affected path.
    SharedRef<StaticMesh> LoadStaticMesh(const std::filesystem::path& path);
}
