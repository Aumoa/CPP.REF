#pragma once

#include "RhiViewport.h"
#include "RhiPipeline.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace libe
{
    class RhiDevice;

    // 128 bytes is the Vulkan minimum guaranteed push-constant capacity.
    using RhiDrawConstants = std::array<float, 32>;


    struct RhiDrawCommand
    {
        std::shared_ptr<RhiPipeline> Pipeline;
        RhiDrawConstants Constants;
        uint32_t ConstantCount;
        uint32_t FirstVertex = 0;
        uint32_t VertexCount;
        RhiViewport Viewport;
        std::shared_ptr<class RhiTexture> Texture = nullptr;
    };

    using RhiRaySurfaceRow = std::array<float, 4>;

    struct RhiRayInstance
    {
        std::shared_ptr<RhiPipeline> Geometry;
        // Three rows of a local-to-world matrix in native instance descriptor order.
        std::array<float, 12> Transform;
        std::shared_ptr<const std::vector<RhiRaySurfaceRow>> VertexNormals;
        std::array<RhiRaySurfaceRow, 3> NormalToWorld;

        std::array<RhiRaySurfaceRow, 2> SurfaceValues = {};
        RhiRaySurfaceRow SurfaceInfo = {}; // Shader ID, roughness, metallic, reserved.

        bool operator==(const RhiRayInstance&) const = default;
    };

    // Six rows per instance, followed by the shared local-space mesh normals.
    std::vector<RhiRaySurfaceRow> BuildRaySurfaceTable(std::span<const RhiRayInstance> instances);

    struct RhiScenePasses
    {
        std::vector<RhiDrawCommand> Geometry;
        std::vector<RhiDrawCommand> RayVisibility;
        std::vector<RhiRayInstance> RayInstances;
    };

    // Main-thread command recording shared by window and offscreen targets.
    // Recorded resource references are retained until submission or cancellation.
    class RhiFrame
    {
    public:
        void AddRayInstance(const RhiRayInstance& instance);

        // Requires an active frame; diagnosed when DO_CHECK is enabled.
        void Draw(const RhiDrawCommand& draw);

        RhiFrame(const RhiFrame&) = delete;
        RhiFrame& operator=(const RhiFrame&) = delete;

    protected:
        RhiFrame() = default;
        ~RhiFrame() = default;

        // Requires an initialized target, nonzero dimensions and no active frame.
        // RGB is linear light; sRGB attachments encode it. Alpha is always linear.
        void BeginFrame(uint32_t width, uint32_t height, const std::array<float, 4>& clearColor);
        void EndRecording();
        void CancelFrame() noexcept;

        const void* m_deviceIdentity = nullptr;
        std::vector<RhiDrawCommand> m_commands;
        RhiScenePasses m_scenePasses;
        std::array<float, 4> m_clearColor{};
        uint32_t m_width = 0;
        uint32_t m_height = 0;
        bool m_recording = false;
    };
}
