#pragma once

#include "Shader.h"
#include "SharedRef.h"
#include "String_.h"
#include <optional>
#include "Material.generated.h"

namespace libe
{
    struct SurfaceReflectance
    {
        float Roughness = 1.0f;
        float Metallic = 0.0f;
    };

    LIBECLASS()
    class Material final : public Asset
    {
        GENERATED_BODY()

    public:
        Material(std::string guid, String name, SharedRef<Shader> shader, SurfacePropertyValues values,
            SurfaceReflectance reflectance = {}, std::optional<std::array<float, 3>> reflectionTint = {});

        const String& GetName() const noexcept;
        const SharedRef<Shader>& GetShader() const noexcept;
        const SurfacePropertyValues& GetValues() const noexcept;
        SurfaceReflectance GetReflectance() const noexcept;
        const std::array<float, 3>& GetReflectionTint() const noexcept;

        // Owner-thread mutation. Render submission captures these values before handing off a frame.
        void SetSurface(SharedRef<Shader> shader, SurfacePropertyValues values, SurfaceReflectance reflectance);

    private:
        String m_name;
        SharedRef<Shader> m_shader;
        SurfacePropertyValues m_values;
        SurfaceReflectance m_reflectance;
        std::array<float, 3> m_reflectionTint;
    };
}
