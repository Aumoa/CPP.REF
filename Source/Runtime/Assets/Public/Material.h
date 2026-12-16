#pragma once

#include "ArchiveSchema.h"
#include "Image.h"
#include "NativeGameApi.h"
#include "Shader.h"
#include "SharedRef.h"
#include "String_.h"
#include <optional>
#include "Material.generated.h"

namespace libe
{
    class Archive;

    struct SurfaceReflectance
    {
        float Roughness = 1.0f;
        float Metallic = 0.0f;
    };

    struct ColorTexture
    {
        std::string Guid;
        Image Pixels;
    };

    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class ASSETS_API Material final : public Asset
    {
        GENERATED_BODY()

    public:
        Material(std::string guid, String name, SharedRef<Shader> shader, SurfacePropertyValues values,
            SurfaceReflectance reflectance = {}, std::optional<std::array<float, 3>> reflectionTint = {},
            std::shared_ptr<const ColorTexture> baseColorTexture = nullptr);

        const String& GetName() const noexcept;
        const SharedRef<Shader>& GetShader() const noexcept;
        const SurfacePropertyValues& GetValues() const noexcept;
        const std::shared_ptr<const ColorTexture>& GetBaseColorTexture() const noexcept;
        SurfaceReflectance GetReflectance() const noexcept;
        const std::array<float, 3>& GetReflectionTint() const noexcept;

        // Owner-thread mutation. Render submission captures these values before handing off a frame.
        void SetSurface(SharedRef<Shader> shader, SurfacePropertyValues values, SurfaceReflectance reflectance);

    private:
        String m_name;
        SharedRef<Shader> m_shader;
        SurfacePropertyValues m_values;
        SurfaceReflectance m_reflectance;
        std::shared_ptr<const ColorTexture> m_baseColorTexture;
        std::array<float, 3> m_reflectionTint;
    };
    LIBE_END_HOST_API

    ASSETS_API void DescribeArchive(ArchiveSchemaBuilder& builder, std::type_identity<SharedPtr<Material>>);
    ASSETS_API void SerializeArchive(Archive& archive, SharedPtr<Material>& value);
}
