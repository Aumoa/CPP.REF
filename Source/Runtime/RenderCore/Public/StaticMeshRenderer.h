#pragma once

#include "Matrix.h"
#include "Renderer.h"
#include "StaticMeshAsset.h"
#include "WeakPtr.h"
#include <unordered_map>

namespace libe
{
    class RhiPipeline;
    class RhiDevice;
    class RhiSwapchain;
    struct RhiViewport;

    class StaticMeshRenderer final : public Renderer
    {
    public:
        void RemoveExpiredMeshes();
        void Record(RhiDevice& device, RhiSwapchain& target, const RhiViewport& viewport,
            const StaticMeshAsset& mesh, const Matrix4x4f& localToClip);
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
