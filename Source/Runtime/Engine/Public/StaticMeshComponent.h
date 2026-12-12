#pragma once

#include "Component.h"
#include "NativeGameApi.h"
#include "Material.h"
#include "MeshViewVisibility.h"
#include "SharedPtr.h"
#include "StaticMesh.h"
#include "StaticMeshComponent.generated.h"

namespace libe
{
#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#pragma warning(push)
#pragma warning(disable: 4251 4275)
#endif
    LIBECLASS()
    class LIBE_GAME_API StaticMeshComponent final : public Component
    {
        GENERATED_BODY()

    public:
        LIBEFUNCTION(Property)
        SharedPtr<StaticMesh> GetMesh() const noexcept;

        LIBEFUNCTION(Property)
        void SetMesh(const SharedPtr<StaticMesh>& mesh) noexcept;

        LIBEFUNCTION(Property)
        SharedPtr<Material> GetMaterial() const noexcept;

        LIBEFUNCTION(Property)
        void SetMaterial(const SharedPtr<Material>& material) noexcept;

        LIBEFUNCTION()
        void SetViewVisibility(const SharedPtr<CameraComponent>& camera, MeshViewVisibility visibility) noexcept
        {
            m_viewFilter.Set(camera, visibility);
        }

        const MeshViewFilter& GetViewFilter() const noexcept
        {
            return m_viewFilter;
        }

    private:
        SharedPtr<StaticMesh> m_mesh;
        SharedPtr<Material> m_material;
        MeshViewFilter m_viewFilter;
    };
#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#pragma warning(pop)
#endif
}
