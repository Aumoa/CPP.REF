#include "StaticMeshComponent.h"

namespace libe
{
    SharedPtr<StaticMesh> StaticMeshComponent::GetMesh() const noexcept
    {
        return m_mesh;
    }

    void StaticMeshComponent::SetMesh(const SharedPtr<StaticMesh>& mesh) noexcept
    {
        m_mesh = mesh;
    }

    SharedPtr<Material> StaticMeshComponent::GetMaterial() const noexcept
    {
        return m_material;
    }

    void StaticMeshComponent::SetMaterial(const SharedPtr<Material>& material) noexcept
    {
        m_material = material;
    }
}
