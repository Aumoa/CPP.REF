#pragma once

#include <Camera.h>
#include <Component.h>

namespace libe
{
    class CameraComponent : public Component
    {
    public:
        explicit CameraComponent(const Camera& camera = Camera()) noexcept;
        ~CameraComponent() noexcept override;

        Camera& GetCamera() noexcept;
        const Camera& GetCamera() const noexcept;
        RenderView CreateRenderView(const RhiViewport& viewport) const;

    private:
        Camera m_camera;
    };
}
