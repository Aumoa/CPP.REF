#include "ProjectedDecalComponent.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace libe
{
    void ProjectedDecalComponent::SetReceiver(const SharedPtr<StaticMeshComponent>& receiver) noexcept
    {
        m_receiver = WeakPtr<const StaticMeshComponent>(receiver);
    }

    void ProjectedDecalComponent::SetMaterial(ProjectedDecalMaterial material) noexcept
    {
        m_material = std::move(material);
    }

    bool ProjectedDecalComponent::SetProjection(const Transformf& worldBox) noexcept
    {
        if (!std::ranges::all_of(worldBox.Scale.Values, [](float extent)
        {
            return extent > 0.0f && std::isfinite(extent);
        }))
        {
            return false;
        }

        try
        {
            m_worldToProjector = worldBox.GetMatrix().Inverse();
            return true;
        }
        catch (const std::domain_error&)
        {
            return false;
        }
    }

    void ProjectedDecalComponent::SetEnabled(bool enabled) noexcept
    {
        m_isEnabled = enabled;
    }

    SharedPtr<const StaticMeshComponent> ProjectedDecalComponent::GetReceiver() const noexcept
    {
        return m_receiver.Lock();
    }

    const ProjectedDecalMaterial& ProjectedDecalComponent::GetMaterial() const noexcept
    {
        return m_material;
    }

    const std::optional<Matrix4x4f>& ProjectedDecalComponent::GetWorldToProjector() const noexcept
    {
        return m_worldToProjector;
    }

    bool ProjectedDecalComponent::IsEnabled() const noexcept
    {
        return m_isEnabled;
    }
}
