#include "StaticMeshComponent.h"

namespace libe
{
    SharedPtr<StaticMeshAsset> StaticMeshComponent::GetMesh() const noexcept
    {
        return m_mesh;
    }

    void StaticMeshComponent::SetMesh(const SharedPtr<StaticMeshAsset>& mesh) noexcept
    {
        m_mesh = mesh;
    }
}
