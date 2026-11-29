#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>

namespace libe
{
    class RhiDevice;
    class RhiPipeline;

    struct RhiVertex
    {
        std::array<float, 3> Position;
        // Linear-light RGB; presentation encodes sRGB on Windows/Linux/macOS.
        std::array<float, 3> Color;
        std::array<float, 3> Normal{};
    };

    // Graphics pipeline with optional immutable float3 position/color/normal vertex input.
    struct RhiPipelineDesc
    {
        std::span<const RhiVertex> Vertices;
        std::span<const std::byte> VertexShader;
        std::span<const std::byte> PixelShader;
        bool AlphaBlend = false;
        bool SamplesTexture = false;
        bool DepthTest = false; // Less comparison with depth writes enabled.
        bool UsesVertexNormal = false;
        bool DepthOnly = false; // Position input only. Requires depth testing and omits the pixel shader.
        bool SamplesDepthMap = false;
        bool WritesGBuffer = false;
        bool SamplesGBuffer = false;
        bool SamplesRayScene = false;
        bool WritesRayVisibility = false;
        bool SamplesRayVisibility = false;
        bool WritesDepthHierarchy = false;
        bool SamplesDepthHierarchy = false;
        bool WritesSceneColor = false;
        bool SamplesSceneColor = false;
        std::string_view VertexEntryPoint = "VertexMain";
        std::string_view PixelEntryPoint = "PixelMain";
        // Reuse another same-device pipeline's immutable vertex input in place of Vertices.
        std::shared_ptr<const RhiPipeline> GeometrySource = nullptr;
    };

    // Native resources retain the device; recorded draw commands retain this object.
    class RhiPipeline final
    {
    public:
        RhiPipeline() noexcept;
        ~RhiPipeline() noexcept;
        RhiPipeline(const RhiPipeline&) = delete;
        RhiPipeline& operator=(const RhiPipeline&) = delete;
        RhiPipeline(RhiPipeline&&) = delete;
        RhiPipeline& operator=(RhiPipeline&&) = delete;

        void Initialize(RhiDevice& device, const RhiPipelineDesc& desc);

    private:
        friend class D3d12FrameTarget;
        friend struct VulkanFrameTarget;
        friend struct MetalFrameEncoder;
        friend class RhiFrame;
        void ValidateDescription(const RhiDevice& device, const RhiPipelineDesc& desc) const;
        void SetDrawContract(const RhiDevice& device, const RhiPipelineDesc& desc) noexcept;

        struct State;
        std::unique_ptr<State> m_state;
        const void* m_deviceIdentity = nullptr;
        uint32_t m_vertexCount = 0;
        bool m_samplesTexture = false;
        bool m_depthOnly = false;
        bool m_samplesDepthMap = false;
        bool m_writesGBuffer = false;
        bool m_samplesGBuffer = false;
        bool m_samplesRayScene = false;
        bool m_writesRayVisibility = false;
        bool m_samplesRayVisibility = false;
        bool m_writesDepthHierarchy = false;
        bool m_samplesDepthHierarchy = false;
        bool m_writesSceneColor = false;
        bool m_samplesSceneColor = false;
    };
}
