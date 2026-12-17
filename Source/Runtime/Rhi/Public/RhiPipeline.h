#pragma once

#include "RhiTexture.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace libe
{
    class RhiDevice;
    class RhiPipeline;

    using RhiPipelineTextures = std::array<std::shared_ptr<RhiTexture>, 4>;

    enum class RhiLightingEffect
    {
        None,
        Shadow,
        AmbientOcclusion,
        Reflection,
        Transparency,
        ShadowRefinement,
    };

    inline constexpr std::size_t kLightingEffectCount = static_cast<std::size_t>(RhiLightingEffect::ShadowRefinement);
    inline constexpr std::size_t kOpaqueLightingEffectCount = static_cast<std::size_t>(RhiLightingEffect::Reflection);

    struct RhiVertex
    {
        std::array<float, 3> Position;
        // Linear-light RGB; presentation encodes sRGB on Windows/Linux/macOS.
        std::array<float, 3> Color;
        std::array<float, 3> Normal{};
    };

    struct RhiSkinVertex
    {
        std::array<float, 3> Position;
        float U;
        std::array<float, 3> Normal;
        float V;
        std::array<uint32_t, 4> Joints;
        std::array<float, 4> Weights;
    };

    struct RhiSkinningDesc
    {
        std::span<const RhiSkinVertex> Vertices;
        std::span<const std::byte> Shader;
        uint32_t PaletteBytes;
    };

    // Graphics pipeline with optional float3 position/color/normal vertex input.
    struct RhiPipelineDesc
    {
        std::span<const RhiVertex> Vertices = {};
        std::span<const std::byte> VertexShader = {};
        std::span<const std::byte> PixelShader = {};
        bool AlphaBlend = false;
        bool SamplesTexture = false; // Per-draw t0, also available alongside the G-buffer in HDR scene draws.
        bool WritesTexture = false; // Color-only attachment, with optional G-buffer sampling in postprocess.
        RhiTextureFormat TextureFormat = RhiTextureFormat::R16Float;
        // Immutable, contiguous t0..t3 inputs with a linear sampler at s0.
        // A scene color pipeline sampling the G-buffer may also bind one immutable texture at t0.
        RhiPipelineTextures Textures{};
        bool DepthTest = false; // Less comparison with depth writes enabled.
        bool UsesVertexNormal = false;
        bool DepthOnly = false;
        bool SamplesDepthMap = false;
        bool WritesGBuffer = false;
        bool SamplesGBuffer = false;
        bool SamplesRayScene = false;
        RhiLightingEffect LightingEffect = RhiLightingEffect::None; // Writes the selected independent effect target.
        bool SamplesVisibility = false; // Reads both Shadow and AmbientOcclusion.
        bool SamplesReflections = false;
        bool SamplesShadowRefinement = false;
        std::optional<RhiLightingEffect> ColorSource = std::nullopt;
        bool WritesHdrSceneColor = false;
        std::string_view VertexEntryPoint = "VertexMain";
        std::string_view PixelEntryPoint = "PixelMain";
        // Reuse another same-device pipeline's vertex input in place of Vertices.
        std::shared_ptr<const RhiPipeline> GeometrySource = nullptr;
        // A backend ray pipeline or compute kernel replaces the graphics stages.
        std::span<const std::byte> RayTracingLibrary = {};
        std::string_view RayEntryPoint = {}; // Required for a ray dispatch pipeline.
        RhiSkinningDesc Skinning = {};
        bool UsesSurfaceMaterials = false;
        uint32_t DynamicVertexCount = 0;
        std::span<const std::byte> DynamicShader = {};
        std::span<const uint32_t> DynamicCornerIds = {};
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

        // Latest ordered upload for subsequent draws, not a GPU completion signal.
        uint64_t GetUploadedRevision() const noexcept
        {
            return m_uploadedRevision;
        }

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
        bool m_dynamic = false;
        std::vector<bool> m_dynamicHeads;
        uint64_t m_uploadedRevision = 0;
        RhiPipelineTextures m_textures{};
        bool m_samplesTexture = false;
        bool m_writesTexture = false;
        bool m_depthOnly = false;
        bool m_samplesDepthMap = false;
        bool m_writesGBuffer = false;
        bool m_samplesGBuffer = false;
        bool m_samplesRayScene = false;
        bool m_usesSurfaceMaterials = false;
        RhiLightingEffect m_lightingEffect = RhiLightingEffect::None;
        bool m_samplesVisibility = false;
        bool m_samplesReflections = false;
        bool m_writesHdrSceneColor = false;
        std::optional<RhiLightingEffect> m_colorSource;
        bool m_dispatchesRays = false;
        uint32_t m_skinPaletteBytes = 0;
    };
}
