#pragma once

#include "Matrix.h"
#include "Renderer.h"
#include "RhiViewport.h"
#include "StaticMeshAsset.h"
#include "Transform.h"
#include "WeakPtr.h"
#include <span>
#include <unordered_map>

namespace libe
{
    class RhiPipeline;
    class RhiDevice;
    class RhiFrame;

    enum class LightingPreference
    {
        RayTracing,
        Rasterize,
    };

    enum class LightingMethod
    {
        None,
        Rasterize,
        RayTracing,
    };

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
        SharedRef<const StaticMeshAsset> Mesh;
        Transformf Transform;
    };

    class StaticMeshRenderer final : public Renderer
    {
    public:
        void RemoveExpiredMeshes();
        LightingMethod Record(RhiDevice& device, RhiFrame& target, std::span<const StaticMeshView> views,
            std::span<const StaticMeshInstance> instances, const DirectionalLight& light, LightingPreference preference);
        virtual void Shutdown() noexcept override;

    private:
        struct MeshEntry
        {
            WeakPtr<const StaticMeshAsset> Mesh;
            std::shared_ptr<RhiPipeline> Pipeline;
            std::shared_ptr<RhiPipeline> DepthPipeline;
            Vector3f BoundsMin;
            Vector3f BoundsMax;
            uint32_t VertexCount;
        };

        const MeshEntry& GetMesh(RhiDevice& device, const StaticMeshAsset& mesh);

        std::unordered_map<const ObjectReferencer*, MeshEntry> m_meshes;
        std::shared_ptr<RhiPipeline> m_lighting;
        std::shared_ptr<RhiPipeline> m_rayLighting;
        std::shared_ptr<RhiPipeline> m_rayVisibility;
    };
}
