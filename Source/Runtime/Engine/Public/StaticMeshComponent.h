#pragma once

#include "Component.h"
#include "NativeGameApi.h"
#include "DynamicMeshSurface.h"
#include "Material.h"
#include "MeshViewVisibility.h"
#include "SharedPtr.h"
#include "StaticMesh.h"
#include "StaticMeshComponent.generated.h"

namespace libe
{
    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class ENGINE_API StaticMeshComponent final : public Component
    {
        GENERATED_BODY()

    public:
        LIBEFUNCTION(Property)
        SharedPtr<StaticMesh> GetMesh() const noexcept;

        LIBEFUNCTION(Property)
        void SetMesh(const SharedPtr<StaticMesh>& mesh) noexcept;

        // Runtime-only opaque geometry. SetMesh and SetDynamicMesh replace each other.
        void SetDynamicMesh(const SharedPtr<DynamicMeshSurface>& surface, uint32_t section);
        std::shared_ptr<const DynamicMeshSnapshot> GetDynamicMesh() const;

        LIBEFUNCTION(Property)
        SharedPtr<Material> GetMaterial() const noexcept;

        LIBEFUNCTION(Property)
        void SetMaterial(const SharedPtr<Material>& material) noexcept;

        LIBEFUNCTION()
        void SetViewVisibility(const SharedPtr<CameraComponent>& camera, MeshViewVisibility visibility) noexcept
        {
            m_viewFilter.Set(camera, visibility);
        }

        // Runtime visibility for ray intersections, independent of direct views.
        LIBEFUNCTION(Property)
        bool IsVisibleInRayTracing() const noexcept
        {
            return m_isVisibleInRayTracing;
        }

        LIBEFUNCTION(Property)
        void SetVisibleInRayTracing(bool visible) noexcept
        {
            m_isVisibleInRayTracing = visible;
        }

        const MeshViewFilter& GetViewFilter() const noexcept
        {
            return m_viewFilter;
        }

    private:
        SharedPtr<StaticMesh> m_mesh;
        SharedPtr<DynamicMeshSurface> m_dynamic;
        uint32_t m_section = 0;
        SharedPtr<Material> m_material;
        MeshViewFilter m_viewFilter;
        bool m_isVisibleInRayTracing = true;
    };
    LIBE_END_HOST_API
}
