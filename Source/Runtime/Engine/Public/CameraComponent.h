#pragma once

#include "Camera.h"
#include "Component.h"
#include "NativeGameApi.h"
#include "CameraComponent.generated.h"

namespace libe
{
    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class ENGINE_API CameraComponent : public Component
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
        bool IsSourceOf(const RenderView& view) const noexcept
        {
            return view.m_cameraId == m_viewId;
        }

    private:
        LIBEPROPERTY()
        Camera m_camera;
        const uint64_t m_viewId;
    };
    LIBE_END_HOST_API
}
