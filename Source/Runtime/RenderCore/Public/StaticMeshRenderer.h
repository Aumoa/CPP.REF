#pragma once

#include "Matrix.h"
#include "Material.h"
#include "Renderer.h"
#include "RhiViewport.h"
#include "StaticMesh.h"
#include "Transform.h"
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace libe
{
    class RhiPipeline;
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
    };

    struct StaticMeshSurface
    {
        std::shared_ptr<const std::vector<std::byte>> PixelShader;
        SurfacePropertyValues Values;
        SurfaceReflectance Reflectance;
        std::array<float, 3> ReflectionTint;
        bool IsUnlit;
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
        void RemoveExpiredMeshes();
        void Record(RhiDevice& device, RhiFrame& target, std::span<const StaticMeshView> views,
            std::span<const StaticMeshInstance> instances,
            const DirectionalLight& light, bool allowRayTracing = true);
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
            std::shared_ptr<RhiPipeline> DepthPipeline;
            std::unordered_map<const std::vector<std::byte>*, SurfacePipeline> Surfaces;
            std::shared_ptr<const std::vector<std::array<float, 4>>> VertexNormals;
            Vector3f BoundsMin;
            Vector3f BoundsMax;
            uint32_t VertexCount;
        };

        MeshEntry& GetMesh(RhiDevice& device, const std::shared_ptr<const StaticMeshData>& data);
        static const std::shared_ptr<RhiPipeline>& GetSurfacePipeline(RhiDevice& device, MeshEntry& mesh,
            const std::shared_ptr<const std::vector<std::byte>>& pixelShader);

        std::unordered_map<const StaticMeshData*, MeshEntry> m_meshes;
        std::shared_ptr<RhiPipeline> m_lighting;
        std::shared_ptr<RhiPipeline> m_rayLighting;
        std::shared_ptr<RhiPipeline> m_rayVisibility;
        std::shared_ptr<RhiPipeline> m_depthHierarchy;
        std::shared_ptr<RhiPipeline> m_sceneColor;
    };
}
