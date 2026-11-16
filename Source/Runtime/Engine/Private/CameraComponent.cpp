#include "CameraComponent.h"
#include "Actor.h"

#include <stdexcept>

namespace libe
{
    CameraComponent::CameraComponent(const Camera& camera) noexcept
        : m_camera(camera)
    {
    }

    CameraComponent::~CameraComponent() noexcept = default;

    Camera& CameraComponent::GetCamera() noexcept
    {
        return m_camera;
    }

    const Camera& CameraComponent::GetCamera() const noexcept
    {
        return m_camera;
    }

    RenderView CameraComponent::CreateRenderView(const RhiViewport& viewport) const
    {
        const auto* owner = GetOwner();
        if (owner == nullptr || !owner->IsComponentAlive(GetHandle()))
        {
            throw std::logic_error("A live attached CameraComponent is required to create a view.");
        }

        return m_camera.CreateRenderView(owner->GetTransform(), viewport);
    }
}
