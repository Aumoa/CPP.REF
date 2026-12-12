#pragma once

#include "StaticMeshRenderer.h"
#include "RhiFrame.h"

namespace libe
{
    // Internal pass seam: borrowed immutable frame inputs; owned pipelines; named effect output.
    // No Scene/Actor/Widget access is allowed while recording on the render thread.
    struct EffectGeometry
    {
        std::shared_ptr<RhiPipeline> Pipeline;
        std::weak_ptr<const void> Source;
        Matrix4x4f LocalToWorld;
        uint32_t VertexCount;
        Vector3f Minimum;
        Vector3f Maximum;
        bool IsCameraOnly;
    };

    struct RayVisibilityQuality
    {
        uint32_t RayCount = 16;
        bool HalfResolution = false;
    };

    struct LightingEffectContext
    {
        RhiDevice& Device;
        RhiFrame& Frame;
        std::span<const EffectGeometry> Geometry;
        std::span<const StaticMeshView> Views;
        const DirectionalLight& Light;
        RayVisibilityQuality Shadows;
        RayVisibilityQuality AmbientOcclusion;
        std::span<const RhiDrawConstants> Constants;
        std::shared_ptr<RhiTexture> RayColors;
    };

    class LightingEffectPass
    {
    public:
        virtual ~LightingEffectPass() noexcept = default;
        virtual bool RequiresRayScene() const noexcept = 0;
        virtual void Record(const LightingEffectContext& context) = 0;
    };

    enum class LightingEffectMethod
    {
        Disabled,
        Raster,
        RayTraced,
    };

    // Fixed built-in catalog for now; implementations share the same input/output contract.
    std::unique_ptr<LightingEffectPass> CreateLightingEffectPass(RhiDevice& device,
        RhiLightingEffect output, LightingEffectMethod method);
}
