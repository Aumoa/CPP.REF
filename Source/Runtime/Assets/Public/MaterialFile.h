#pragma once

#include "Material.h"
#include <filesystem>

namespace libe
{
    std::string SerializeMaterial(const Material& material);
    // Replaces an existing material document, retaining its GUID and metadata verbatim.
    void SaveMaterial(const std::filesystem::path& path, const Material& material);
}
