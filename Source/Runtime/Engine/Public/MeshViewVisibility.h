#pragma once

#include "CameraComponent.h"
#include "WeakPtr.h"

namespace libe
{
    LIBEENUM()
    enum class MeshViewVisibility : uint8_t
    {
        Default,
        HiddenInCamera,
        OnlyInCamera,
    };

    // A runtime rule for the direct views of one CameraComponent.
    class MeshViewFilter final
    {
    public:
        void Set(const SharedPtr<CameraComponent>& camera, MeshViewVisibility visibility) noexcept
        {
            m_visibility = visibility;
            m_camera = visibility == MeshViewVisibility::Default ?
                WeakPtr<const CameraComponent>() : WeakPtr<const CameraComponent>(camera);
        }

        MeshViewVisibility GetVisibility() const noexcept
        {
            return m_visibility;
        }

        SharedPtr<const CameraComponent> GetCamera() const noexcept
        {
            return m_camera.Lock();
        }

    private:
        WeakPtr<const CameraComponent> m_camera;
        MeshViewVisibility m_visibility = MeshViewVisibility::Default;
    };
}
