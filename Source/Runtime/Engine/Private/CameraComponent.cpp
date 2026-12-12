#include "CameraComponent.h"
#include "Actor.h"

#include <atomic>
#include <stdexcept>

namespace libe
{
    namespace
    {
        constinit std::atomic<uint64_t> s_nextCameraViewId = 1;
    }

    CameraComponent::CameraComponent(const Camera& camera) noexcept
        : m_camera(camera)
        , m_viewId(s_nextCameraViewId.fetch_add(1, std::memory_order_relaxed))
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

        auto view = m_camera.CreateRenderView(Transformf
        {
            .Position = owner->GetWorldPosition(),
            .Rotation = owner->GetWorldRotation(),
        }, viewport);
        view.m_cameraId = m_viewId;
        return view;
    }
}
