#pragma once

#include "Camera.h"
#include "Component.h"
#include "CameraComponent.generated.h"

namespace libe
{
    LIBECLASS()
    class CameraComponent : public Component
    {
        GENERATED_BODY()

    public:
        explicit CameraComponent(const Camera& camera = Camera()) noexcept;
        virtual ~CameraComponent() noexcept override;

        Camera& GetCamera() noexcept;
        const Camera& GetCamera() const noexcept;
        RenderView CreateRenderView(const RhiViewport& viewport) const;

    private:
        Camera m_camera;
    };
}
