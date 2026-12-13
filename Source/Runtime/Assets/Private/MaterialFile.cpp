#include "MaterialFile.h"
#include "AssetMetadata.h"
#include <fmt/format.h>
#include <fstream>
#include <random>
#include <stdexcept>

namespace libe
{
    std::string SerializeMaterial(const Material& material)
    {
        const auto& shader = material.GetShader();
        if (!IsAssetGuid(shader->GetGuid()))
        {
            throw std::runtime_error("Saving a Material requires a persistent Shader GUID.");
        }

        const auto reflectance = material.GetReflectance();
        const auto& tint = material.GetReflectionTint();
        auto result = fmt::format("version: 1\nshader: {}\nroughness: {:.9g}\nmetallic: {:.9g}\n"
            "reflectionTint: [{:.9g}, {:.9g}, {:.9g}]\n",
            shader->GetGuid(), reflectance.Roughness, reflectance.Metallic, tint[0], tint[1], tint[2]);
        if (const auto& texture = material.GetBaseColorTexture())
        {
            result += fmt::format("baseColorTexture: {}\n", texture->Guid);
        }
        const auto properties = shader->GetProperties();
        result += properties.empty() ? "properties: {}\n" : "properties:\n";
        for (std::size_t index = 0; index < properties.size(); ++index)
        {
            std::string name = "'";
            for (const char value : properties[index].Name)
            {
                name += value == '\'' ? "''" : std::string(1, value);
            }
            name += '\'';
            result += fmt::format("  {}: ", name);
            const auto& value = material.GetValues()[index];
            if (properties[index].ComponentCount == 1)
            {
                result += fmt::format("{:.9g}\n", value[0]);
            }
            else
            {
                result += '[';
                for (uint32_t channel = 0; channel < properties[index].ComponentCount; ++channel)
                {
                    result += fmt::format("{}{:.9g}", channel == 0 ? "" : ", ", value[channel]);
                }
                result += "]\n";
            }
        }
        return result;
    }

    void SaveMaterial(const std::filesystem::path& path, const Material& material)
    {
        namespace fs = std::filesystem;
        const auto metadata = LoadAssetMetadata(path);
        if (metadata.Type != kMaterialAssetType || metadata.Guid != material.GetGuid() ||
            !fs::is_regular_file(fs::symlink_status(path)))
        {
            throw std::runtime_error("Material destination changed. Refresh the asset registry before saving.");
        }
        const auto contents = SerializeMaterial(material);
        std::random_device random;
        const auto temporary = path.parent_path() / fmt::format(".libesave-material-{:08x}", random());
        if (!fs::create_directory(temporary))
        {
            throw std::runtime_error("Could not reserve a directory for saving the Material.");
        }

        const auto payload = temporary / "payload";
        std::error_code ignored;
        try
        {
            std::ofstream stream(payload, std::ios::binary);
            stream.write(contents.data(), static_cast<std::streamsize>(contents.size()));
            stream.close();
            if (!stream)
            {
                throw std::runtime_error("Could not write the temporary Material file.");
            }
            fs::rename(payload, path);
        }
        catch (...)
        {
            fs::remove(payload, ignored);
            fs::remove(temporary, ignored);
            throw;
        }
        fs::remove(temporary, ignored);
    }
}
