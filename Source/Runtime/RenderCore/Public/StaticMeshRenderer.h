#pragma once

#include "Matrix.h"
#include "Renderer.h"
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
    struct RhiViewport;

    struct DirectionalLight
    {
        Vector3f TowardLight;
        Vector3f Radiance;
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
        void Record(RhiDevice& device, RhiFrame& target, const RhiViewport& viewport,
            std::span<const StaticMeshInstance> instances, const Matrix4x4f& worldToClip,
            const DirectionalLight& light);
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
    };
}
