#pragma once

#include "Component.h"
#include "Material.h"
#include "SkeletalMesh.h"
#include "SkeletalMeshComponent.generated.h"

namespace libe
{
    LIBECLASS()
    class SkeletalMeshComponent final : public Component
    {
        GENERATED_BODY()

    public:
        LIBEFUNCTION(Property)
        SharedPtr<SkeletalMesh> GetMesh() const noexcept
        {
            return m_mesh;
        }

        LIBEFUNCTION(Property)
        void SetMesh(const SharedPtr<SkeletalMesh>& mesh) noexcept
        {
            m_mesh = mesh;
        }

        LIBEFUNCTION(Property)
        SharedPtr<Material> GetMaterial() const noexcept
        {
            return m_material;
        }

        LIBEFUNCTION(Property)
        void SetMaterial(const SharedPtr<Material>& material) noexcept
        {
            m_material = material;
        }

    private:
        SharedPtr<SkeletalMesh> m_mesh;
        SharedPtr<Material> m_material;
    };
}
