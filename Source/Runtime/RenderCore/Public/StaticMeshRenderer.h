#pragma once

#include "Matrix.h"
#include "Material.h"
#include "Renderer.h"
#include "RhiViewport.h"
#include "RhiPipeline.h"
#include "StaticMesh.h"
#include "Transform.h"
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace libe
{
    class RhiDevice;
    class RhiFrame;

    struct DirectionalLight
    {
        Vector3f TowardLight;
        Vector3f Radiance;
        // Temporary shadow experiment: low 5 bits are rays, bit 5 selects half resolution.
        uint32_t ShadowExperiment = 16;
    };

    struct StaticMeshView
    {
        RhiViewport Viewport;
        Matrix4x4f WorldToClip;
        Vector3f CameraPosition;
    };

    struct StaticMeshSurface
    {
        std::shared_ptr<const std::vector<std::byte>> PixelShader;
        SurfacePropertyValues Values;
        SurfaceReflectance Reflectance;
        uint32_t RayId = 0;
    };

    struct StaticMeshInstance
    {
        std::shared_ptr<const StaticMeshData> Mesh;
        Transformf Transform;
        std::optional<StaticMeshSurface> Surface;
    };

    class StaticMeshRenderer final : public Renderer
    {
    public:
        // Temporary process-wide editor controls, captured before render-thread submission.
        static void SetShadowExperiment(uint32_t rayCount, bool halfResolution) noexcept;
        static uint32_t GetShadowExperiment() noexcept;
        void RemoveExpiredMeshes();
        void Record(RhiDevice& device, RhiFrame& target, std::span<const StaticMeshView> views,
            std::span<const StaticMeshInstance> instances,
            const DirectionalLight& light);
        virtual void Shutdown() noexcept override;

    private:
        struct SurfacePipeline
        {
            std::weak_ptr<const std::vector<std::byte>> PixelShader;
            std::shared_ptr<RhiPipeline> Pipeline;
        };

        struct MeshEntry
        {
            std::weak_ptr<const StaticMeshData> Mesh;
            std::shared_ptr<RhiPipeline> Pipeline;
            std::unordered_map<const std::vector<std::byte>*, SurfacePipeline> Surfaces;
            std::shared_ptr<const std::vector<std::array<float, 4>>> VertexNormals;
            uint32_t VertexCount;
        };

        void PreparePipelines(RhiDevice& device, bool useRayTracing, bool useRayDispatch);
        MeshEntry& GetMesh(RhiDevice& device, const std::shared_ptr<const StaticMeshData>& data);
        static const std::shared_ptr<RhiPipeline>& GetSurfacePipeline(RhiDevice& device, MeshEntry& mesh,
            const std::shared_ptr<const std::vector<std::byte>>& pixelShader);

        std::unordered_map<const StaticMeshData*, MeshEntry> m_meshes;
        std::shared_ptr<RhiPipeline> m_lighting;
        std::shared_ptr<RhiPipeline> m_rayLighting;
        std::array<std::shared_ptr<RhiPipeline>, kRayEffectCount> m_rayEffects;
    };
}
