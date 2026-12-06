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

    Camera CameraComponent::GetCameraValue() const noexcept
    {
        return m_camera;
    }

    void CameraComponent::SetCamera(const Camera& camera) noexcept
    {
        m_camera = camera;
    }

    RenderView CameraComponent::CreateRenderView(const RhiViewport& viewport) const
    {
        const auto* owner = GetOwner();
        if (!IsAttached())
        {
            throw std::logic_error("A live attached CameraComponent is required to create a view.");
        }

        return m_camera.CreateRenderView(Transformf
        {
            .Position = owner->GetWorldPosition(),
            .Rotation = owner->GetWorldRotation(),
        }, viewport);
    }
}
