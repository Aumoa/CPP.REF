#pragma once

#include "Shader.h"
#include "SharedRef.h"
#include "String_.h"
#include "Material.generated.h"

namespace libe
{
    LIBECLASS()
    class Material final : public Asset
    {
        GENERATED_BODY()

    public:
        Material(std::string guid, String name, SharedRef<Shader> shader, SurfacePropertyValues values);

        const String& GetName() const noexcept;
        const SharedRef<Shader>& GetShader() const noexcept;
        const SurfacePropertyValues& GetValues() const noexcept;

    private:
        String m_name;
        SharedRef<Shader> m_shader;
        SurfacePropertyValues m_values;
    };
}
