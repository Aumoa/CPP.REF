#pragma once

#include "Matrix.h"
#include "Renderer.h"
#include "StaticMeshAsset.h"
#include "Transform.h"
#include "WeakPtr.h"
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

    class StaticMeshRenderer final : public Renderer
    {
    public:
        void RemoveExpiredMeshes();
        void Record(RhiDevice& device, RhiFrame& target, const RhiViewport& viewport,
            const StaticMeshAsset& mesh, const Transformf& transform, const Matrix4x4f& localToClip,
            const DirectionalLight& light);
        virtual void Shutdown() noexcept override;

    private:
        struct MeshEntry
        {
            WeakPtr<const StaticMeshAsset> Mesh;
            std::shared_ptr<RhiPipeline> Pipeline;
            uint32_t VertexCount;
        };

        std::unordered_map<const ObjectReferencer*, MeshEntry> m_meshes;
    };
}
