#pragma once

#include "Matrix.h"
#include "Renderer.h"
#include "RhiViewport.h"
#include <memory>

namespace libe
{
    class RhiDevice;
    class RhiPipeline;
    class RhiFrame;

    class SkyRenderer final : public Renderer
    {
    public:
        void Initialize(RhiDevice& device);
        virtual void Shutdown() noexcept override;
        void Record(RhiFrame& target, const RhiViewport& viewport, const Matrix4x4f& view,
            const Matrix4x4f& projection, const Vector3f& towardSun, const Vector3f& sunRadiance) const;

    private:
        std::shared_ptr<RhiPipeline> m_pipeline;
    };
}
