#pragma once

#include "RhiViewport.h"
#include "RhiPipeline.h"
#include "RhiGpuProfiler.h"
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

    inline constexpr uint8_t kRhiOpaqueRayMask = 0x01;
    inline constexpr uint8_t kRhiTranslucentRayMask = 0x02;
    inline constexpr uint8_t kRhiFaceShadowRayMask = 0x04;
    inline constexpr uint8_t kRhiSurfaceOverlayRayMask = 0x08;
    inline constexpr uint8_t kRhiSecondaryTranslucentRayMask = 0x10;

    enum class RhiColorPass
    {
        Scene,
        Overlay,
    };

    // Ray transparency keeps the material atlas at t0 and reads the HDR snapshot at t8.
    // Only raster receivers need the additional light, radiance and camera/shader rows.
    struct RhiRayTransparencyInputs
    {
        std::shared_ptr<class RhiTexture> SceneColor;
        std::array<float, 12> SurfaceConstants = {};
    };

    inline constexpr uint32_t kRaySurfaceConstantBytes = sizeof(RhiDrawConstants) +
        sizeof(RhiRayTransparencyInputs::SurfaceConstants);

    struct RhiDrawCommand
    {
        std::shared_ptr<RhiPipeline> Pipeline;
        RhiDrawConstants Constants;
        uint32_t ConstantCount;
        uint32_t FirstVertex = 0;
        uint32_t VertexCount;
        RhiViewport Viewport;
        std::shared_ptr<class RhiTexture> Texture = nullptr;
        RhiColorPass ColorPass = RhiColorPass::Scene;
        std::shared_ptr<const RhiRayTransparencyInputs> RayTransparency = nullptr;
    };

    using RhiRaySurfaceRow = std::array<float, 4>;

    struct RhiRayOverlayLayer
    {
        uint32_t ShaderId;
        uint32_t MaterialRow;
        std::array<uint32_t, 3> BaseColorTexture; // First texel plus one, width, height.

        bool operator==(const RhiRayOverlayLayer&) const = default;
    };

    struct RhiRayInstance
    {
        std::shared_ptr<RhiPipeline> Geometry;
        // Three rows of a local-to-world matrix in native instance descriptor order.
        std::array<float, 12> Transform;
        std::shared_ptr<const std::vector<RhiRaySurfaceRow>> VertexNormals;
        std::array<RhiRaySurfaceRow, 3> NormalToWorld;

        uint32_t MaterialRow = 0;
        RhiRaySurfaceRow SurfaceInfo = {}; // Shader ID, roughness, metallic, face shadow group.
        // Includes GPU-resident normal streams for non-skeletal deformations.
        uint64_t SkinRevision = 0;
        uint32_t SkinVertexCount = 0;
        uint8_t Mask = kRhiOpaqueRayMask;
        // Up to two triangle-list UVs per row. A missing UV channel uses (0, 0).
        std::shared_ptr<const std::vector<RhiRaySurfaceRow>> VertexUvs = nullptr;
        std::array<uint32_t, 3> BaseColorTexture = {}; // First texel plus one, width, height.
        // Coincident surface layers in raster submission order.
        std::vector<RhiRayOverlayLayer> OverlayLayers = {};

        struct ProjectedDecal
        {
            std::array<RhiRaySurfaceRow, 3> WorldToProjector;
            RhiRaySurfaceRow Tint;
            std::array<uint32_t, 3> Texture;

            bool operator==(const ProjectedDecal&) const = default;
        };
        std::vector<ProjectedDecal> ProjectedDecals = {};

        bool operator==(const RhiRayInstance&) const = default;
    };

    struct RhiRayNormalCopy
    {
        const RhiPipeline* Geometry;
        uint32_t VertexCount;
        uint32_t DestinationRow;
        uint64_t ResidentRevision = 0;
        uint64_t Revision = 0;
    };

    struct RhiRaySurfaceLayout
    {
        struct Block
        {
            // Retain the immutable array or GPU geometry while its address is a cache key.
            std::shared_ptr<const void> Source;
            uint32_t First;
            uint32_t Count;
            uint64_t Revision;
        };

        uint32_t Capacity = 0;
        uint32_t PrefixCapacity = 0;
        std::vector<Block> Blocks;
    };

    struct RhiRaySurfaceTable
    {
        std::vector<RhiRaySurfaceRow> Rows;
        std::vector<RhiRayNormalCopy> SkinNormals;
        uint32_t RowCount;
        struct Upload
        {
            uint32_t Source;
            uint32_t Destination;
            uint32_t Count;
        };

        std::vector<Upload> Uploads;
        RhiRaySurfaceLayout Layout;
        RaySurfaceRebuild Rebuild = RaySurfaceRebuild::NotRequired;
    };

    RhiRaySurfaceTable BuildRaySurfaceTable(std::span<const RhiRayInstance> instances);

    // Pack changed CPU rows for the target's completed layout. Publish Layout after submission.
    RhiRaySurfaceTable BuildRaySurfaceUpdate(std::span<const RhiRayInstance> instances,
        const RhiRaySurfaceLayout& resident);

    struct RhiVertexRange
    {
        uint32_t First;
        uint32_t Count;
    };

    struct RhiVertexEdit
    {
        uint32_t FirstCorner;
        std::array<float, 3> Position;
        // Adjacent sections can be culled or independently resident.
        std::optional<std::array<float, 3>> SharedNormal;
    };

    // Packed triangle-list slices, in destination order. The first update covers
    // the whole buffer. Advance the revision only after successful submission.
    struct RhiVertexUpdate
    {
        std::shared_ptr<RhiPipeline> Geometry;
        uint64_t Revision;
        bool PositionsChanged;
        std::vector<RhiVertexRange> Ranges;
        std::vector<RhiVertex> Vertices;
        // Alternatively, sorted fan heads. Ranges still describe the ray normal copies.
        std::vector<RhiVertexEdit> Edits = {};
    };

    struct RhiSkinningJob
    {
        std::shared_ptr<RhiPipeline> Geometry;
        std::shared_ptr<const void> PaletteOwner;
        std::span<const std::byte> Palette;
        uint64_t Revision;
        uint32_t MaterialRow = 0;
        bool HasPose = true;
    };

    inline constexpr uint32_t kSkinningGroupSize = 64;
    inline constexpr uint32_t kSkinningMaxGroupsX = 65535;

    struct RhiSkinningConstants
    {
        uint32_t VertexCount;
        uint32_t MaterialRow;
        uint32_t HasPose;
    };

    constexpr std::size_t LightingEffectIndex(RhiLightingEffect effect) noexcept
    {
        return static_cast<std::size_t>(effect) - 1;
    }

    inline constexpr std::array kLightingGpuPasses
    {
        RhiGpuPass::Shadow, RhiGpuPass::AmbientOcclusion, RhiGpuPass::Reflection, RhiGpuPass::Transparency,
        RhiGpuPass::ShadowRefinement,
    };

    struct RhiDepthMapPass
    {
        static constexpr uint32_t kResolution = 2048;
        std::vector<RhiDrawCommand> Commands;
    };

    struct RhiTexturePass
    {
        std::shared_ptr<class RhiTexture> Target = nullptr;
        std::vector<RhiDrawCommand> Commands = {};
        std::optional<RhiGpuPass> Timing = std::nullopt;
    };

    struct RhiFramePasses
    {
        RhiDepthMapPass DepthMap;
        std::vector<RhiDrawCommand> GBuffer;
        // Depth consumers can require a clear even when there are no opaque draws.
        bool UsesGBuffer = false;
        // Each effect owns a separate output.
        std::array<std::vector<RhiDrawCommand>, kLightingEffectCount> LightingEffects;
        // Resolve opaque lighting and surface overlays before camera transparency when sampling the scene.
        std::array<RhiTexturePass, 2> OpaqueScenePasses;
        std::size_t OpaqueScenePassCount = 0;
        static constexpr std::array EffectOrder
        {
            RhiLightingEffect::Shadow, RhiLightingEffect::AmbientOcclusion, RhiLightingEffect::Reflection,
            RhiLightingEffect::ShadowRefinement, RhiLightingEffect::Transparency,
        };

        // Scene color includes the background and deferred lighting resolve.
        std::vector<RhiDrawCommand> SceneColor;
        std::shared_ptr<class RhiTexture> SceneColorTarget;
        // A null output means the final window/offscreen color attachment.
        std::vector<RhiTexturePass> PostProcess;
        std::vector<RhiDrawCommand> Overlay;
        std::vector<RhiTexturePass> TexturePasses;
        std::vector<RhiRayInstance> RayInstances;
        std::vector<RhiSkinningJob> Skinning;
        std::vector<RhiVertexUpdate> VertexUpdates;
        std::vector<RhiRaySurfaceRow> SurfaceMaterials;
        std::shared_ptr<RhiGpuProfiler> Profiler;
        RhiFrameTimeline Timeline = {};
        std::optional<RhiRenderPreparation> Preparation;

        std::span<const RhiTexturePass> GetOpaqueScenePasses() const noexcept
        {
            return std::span(OpaqueScenePasses).first(OpaqueScenePassCount);
        }

        // Adjacent passes with the same label share a GPU interval.
        bool StartsPostProcessTiming(std::size_t index) const noexcept
        {
            const auto timing = PostProcess[index].Timing;
            return timing && (index == 0 || PostProcess[index - 1].Timing != timing);
        }

        bool EndsPostProcessTiming(std::size_t index) const noexcept
        {
            const auto timing = PostProcess[index].Timing;
            return timing && (index + 1 == PostProcess.size() || PostProcess[index + 1].Timing != timing);
        }
    };

    // CPU command recording shared by window and offscreen targets.
    // Recorded resource references are retained until submission or cancellation.
    class RhiFrame
    {
    public:
        RhiViewport GetExtent() const noexcept
        {
            return RhiViewport{0, 0, m_width, m_height};
        }

        // Redirect pending scene draws into a read-only HDR input. Snapshots run in recording
        // order before camera transparency, up to two per frame with distinct targets.
        void FinishOpaqueScene(const std::shared_ptr<RhiTexture>& snapshot);

        // Redirect scene color and execute ordered color-only passes before display overlays.
        void SetPostProcess(const std::shared_ptr<class RhiTexture>& sceneColor,
            std::span<const RhiTexturePass> passes);
        void AddRayInstance(const RhiRayInstance& instance);
        void AddVertexUpdate(RhiVertexUpdate update);
        void AddSkinning(const RhiSkinningJob& job);
        uint32_t AddSurfaceMaterial(RhiRaySurfaceRow header, std::span<const RhiRaySurfaceRow> values);
        void SetGpuProfiler(const std::shared_ptr<RhiGpuProfiler>& profiler, RhiFrameTimeline timeline = {},
            const std::optional<RhiRenderPreparation>& preparation = {});

        // Requires an active frame; diagnosed when DO_CHECK is enabled.
        void Draw(const RhiDrawCommand& draw);
        // Clear a color attachment to transparent, draw, then make it sampleable.
        // Executed before display overlays, in recording order, and included in overlay GPU timing.
        void DrawToTexture(const std::shared_ptr<class RhiTexture>& texture,
            std::span<const RhiDrawCommand> commands);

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
        RhiFramePasses m_framePasses;
        std::array<float, 4> m_clearColor{};
        uint32_t m_width = 0;
        uint32_t m_height = 0;
        bool m_recording = false;

    private:
        void ValidateDraw(const RhiDrawCommand& draw, uint32_t width, uint32_t height, bool texturePass) const;
    };
}
