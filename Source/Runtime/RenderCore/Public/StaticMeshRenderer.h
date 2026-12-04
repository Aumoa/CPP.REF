#pragma once

#include "Matrix.h"
#include "Material.h"
#include "Renderer.h"
#include "RenderSettings.h"
#include "RhiViewport.h"
#include "RhiPipeline.h"
#include "MeshAsset.h"
#include "Transform.h"
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace libe
{
    class LightingEffectPass;
    class RhiDevice;
    class RhiFrame;

    struct DirectionalLight
    {
        Vector3f TowardLight;
        Vector3f Radiance;
    };

    struct StaticMeshView
    {
        RhiViewport Viewport;
        Matrix4x4f WorldToClip;
        Vector3f CameraPosition;
        bool ShowsSelectionOutline = false;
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
        std::shared_ptr<const MeshGeometry> Mesh;
        Transformf Transform;
        std::optional<StaticMeshSurface> Surface;
        bool IsSelected = false;
        std::shared_ptr<const MeshDeformationSource> DeformationSource = nullptr;
        std::shared_ptr<const MeshDeformation> Deformation = nullptr;
    };

    class StaticMeshRenderer final : public Renderer
    {
    public:
        StaticMeshRenderer();
        virtual ~StaticMeshRenderer() noexcept override;
        void RemoveExpiredMeshes();
        void Record(RhiDevice& device, RhiFrame& target, std::span<const StaticMeshView> views,
            std::span<const StaticMeshInstance> instances,
            const DirectionalLight& light, const RenderSettings& settings = RenderSettings());
        virtual void Shutdown() noexcept override;

    private:
        struct SurfacePipeline
        {
            std::weak_ptr<const std::vector<std::byte>> PixelShader;
            std::shared_ptr<RhiPipeline> Pipeline;
        };

        struct MeshEntry
        {
            std::weak_ptr<const void> Source;
            std::shared_ptr<RhiPipeline> Pipeline;
            std::unordered_map<const std::vector<std::byte>*, SurfacePipeline> Surfaces;
            std::shared_ptr<const std::vector<std::array<float, 4>>> VertexNormals;
            uint32_t VertexCount;
            Vector3f Minimum;
            Vector3f Maximum;
            uint64_t Revision = 0;
        };

        void PreparePipelines(RhiDevice& device, const RenderSettings& settings);
        MeshEntry& GetMesh(RhiDevice& device, const StaticMeshInstance& instance);
        static const std::shared_ptr<RhiPipeline>& GetSurfacePipeline(RhiDevice& device, MeshEntry& mesh,
            const std::shared_ptr<const std::vector<std::byte>>& pixelShader);

        std::unordered_map<const void*, MeshEntry> m_meshes;
        std::vector<RhiVertex> m_vertices;
        std::shared_ptr<RhiPipeline> m_lighting;
        std::shared_ptr<RhiPipeline> m_selectionOutline;
        std::array<std::unique_ptr<LightingEffectPass>, kLightingEffectCount> m_effects;
        std::optional<RenderSettings> m_settings;
    };
}
