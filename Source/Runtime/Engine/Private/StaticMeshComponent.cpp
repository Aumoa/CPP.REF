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
}
