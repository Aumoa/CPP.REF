#pragma once

#include "Matrix.h"
#include "Material.h"
#include "Renderer.h"
#include "RhiViewport.h"
#include "StaticMesh.h"
#include "Transform.h"
#include "WeakPtr.h"
#include <span>
#include <unordered_map>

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
    };

    struct StaticMeshInstance
    {
        SharedRef<const StaticMesh> Mesh;
        Transformf Transform;
        SharedPtr<Material> MaterialAsset = nullptr;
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
            WeakPtr<const Shader> ShaderAsset;
            std::shared_ptr<RhiPipeline> Pipeline;
        };

        struct MeshEntry
        {
            WeakPtr<const StaticMesh> Mesh;
            std::shared_ptr<RhiPipeline> Pipeline;
            std::shared_ptr<RhiPipeline> DepthPipeline;
            std::unordered_map<const ObjectReferencer*, SurfacePipeline> Surfaces;
            Vector3f BoundsMin;
            Vector3f BoundsMax;
            uint32_t VertexCount;
        };

        MeshEntry& GetMesh(RhiDevice& device, const StaticMesh& mesh);
        static const std::shared_ptr<RhiPipeline>& GetSurfacePipeline(RhiDevice& device, MeshEntry& mesh, const Shader& shader);

        std::unordered_map<const ObjectReferencer*, MeshEntry> m_meshes;
        std::shared_ptr<RhiPipeline> m_lighting;
        std::shared_ptr<RhiPipeline> m_rayLighting;
        std::shared_ptr<RhiPipeline> m_rayVisibility;
    };
}
