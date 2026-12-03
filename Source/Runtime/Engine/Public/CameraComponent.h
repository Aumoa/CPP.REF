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
        LIBEFUNCTION(Property, Name=Camera)
        Camera GetCameraValue() const noexcept;
        LIBEFUNCTION(Property, Name=Camera)
        void SetCamera(const Camera& camera) noexcept;
        RenderView CreateRenderView(const RhiViewport& viewport) const;

    private:
        LIBEPROPERTY()
        Camera m_camera;
    };
}
