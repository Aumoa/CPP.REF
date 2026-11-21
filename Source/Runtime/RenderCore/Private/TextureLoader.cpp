#include "TextureLoader.h"
#include "Image.h"
#include "RhiTexture.h"

namespace libe
{
    std::shared_ptr<RhiTexture> LoadTexture(RhiDevice& device, const std::filesystem::path& path)
    {
        const auto image = Image::Load(path);
        auto texture = std::make_shared<RhiTexture>();
        texture->Initialize(device, RhiTextureDesc
        {
            .Width = image.GetWidth(),
            .Height = image.GetHeight(),
            .Pixels = image.GetPixels(),
            .Format = RhiTextureFormat::Rgba8Srgb,
        });
        return texture;
    }
}
