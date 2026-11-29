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

    using RhiDepthMapTransform = std::array<float, 16>;

    struct RhiDrawCommand
    {
        std::shared_ptr<RhiPipeline> Pipeline;
        RhiDrawConstants Constants;
        uint32_t ConstantCount;
        uint32_t FirstVertex = 0;
        uint32_t VertexCount;
        RhiViewport Viewport;
        std::shared_ptr<class RhiTexture> Texture = nullptr;
        uint32_t DepthMapTransformIndex = 0;
    };

    // A depth-only pass precedes the color pass. Its depth map is sampled by the latter.
    struct RhiDepthMapPass
    {
        static constexpr uint32_t kResolution = 2048;
        std::vector<RhiDepthMapTransform> SampleTransforms;
        std::vector<RhiDrawCommand> Commands;
        bool IsEnabled() const noexcept
        {
            return !SampleTransforms.empty();
        }
    };

    using RhiRaySurfaceRow = std::array<float, 4>;

    struct RhiRayInstance
    {
        std::shared_ptr<RhiPipeline> Geometry;
        // Three rows of a local-to-world matrix in native instance descriptor order.
        std::array<float, 12> Transform;
        std::shared_ptr<const std::vector<RhiRaySurfaceRow>> VertexNormals;
        std::array<RhiRaySurfaceRow, 3> NormalToWorld;
        RhiRaySurfaceRow BaseColorAndMetallic; // Negative metallic identifies Unlit.

        bool operator==(const RhiRayInstance&) const = default;
    };

    // Four rows per instance, followed by the shared local-space mesh normals.
    std::vector<RhiRaySurfaceRow> BuildRaySurfaceTable(std::span<const RhiRayInstance> instances);

    struct RhiDepthHierarchyPass
    {
        // Matches the 4x4 and 16x16 reduction levels in StaticMesh.hlsl.
        static constexpr RhiViewport GetViewport(uint32_t width, uint32_t height) noexcept
        {
            return RhiViewport
            {
                .Width = width / 4 + (width % 4 != 0) + width / 16 + (width % 16 != 0),
                .Height = height / 4 + (height % 4 != 0),
            };
        }
    };

    struct RhiScenePasses
    {
        RhiDepthMapPass DepthMap;
        std::vector<RhiDrawCommand> Geometry;
        std::vector<RhiDrawCommand> RayVisibility;
        std::vector<RhiDrawCommand> DepthHierarchy;
        std::vector<RhiDrawCommand> SceneColor;
        std::vector<RhiRayInstance> RayInstances;
    };

    // Main-thread command recording shared by window and offscreen targets.
    // Recorded resource references are retained until submission or cancellation.
    class RhiFrame
    {
    public:
        // Enables the depth map and registers a view's color-clip to depth-map-clip transform.
        uint32_t AddDepthMapTransform(const RhiDepthMapTransform& transform);
        void AddRayInstance(const RhiRayInstance& instance);
        RhiViewport GetDepthHierarchyViewport() const noexcept;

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
