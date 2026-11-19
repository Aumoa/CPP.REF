#pragma once

#include <filesystem>
#include <memory>

namespace libe
{
    class RhiDevice;
    class RhiTexture;

    // Decodes JPEG, PNG or TGA and synchronously uploads it as RGBA8 UNORM.
    std::shared_ptr<RhiTexture> LoadTexture(RhiDevice& device, const std::filesystem::path& path);
}
