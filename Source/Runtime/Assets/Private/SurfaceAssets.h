#pragma once

#include "Material.h"
#include <filesystem>

namespace libe
{
    class AssetRegistry;

    SharedRef<Shader> LoadCompiledSurfaceShader(const std::filesystem::path& path, std::string guid);
    SharedRef<Material> LoadSurfaceMaterial(
        const std::filesystem::path& path, std::string guid, const AssetRegistry& registry);
}
