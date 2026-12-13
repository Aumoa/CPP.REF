#include "StaticMeshComponent.h"

namespace libe
{
    SharedPtr<StaticMesh> StaticMeshComponent::GetMesh() const noexcept
    {
        return m_mesh;
    }

    void StaticMeshComponent::SetMesh(const SharedPtr<StaticMesh>& mesh) noexcept
    {
        m_dynamic = nullptr;
        m_mesh = mesh;
    }

    void StaticMeshComponent::SetDynamicMesh(const SharedPtr<DynamicMeshSurface>& surface, uint32_t section)
    {
        if (surface)
        {
            surface->GetSection(section);
        }
        m_mesh = nullptr;
        m_dynamic = surface;
        m_section = section;
    }

    std::shared_ptr<const DynamicMeshSnapshot> StaticMeshComponent::GetDynamicMesh() const
    {
        return m_dynamic ? m_dynamic->GetSection(m_section) : nullptr;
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
