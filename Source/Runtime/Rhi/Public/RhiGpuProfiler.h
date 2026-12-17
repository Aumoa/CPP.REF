#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>

namespace libe
{
    enum class RhiGpuPass
    {
        GBuffer,
        Shadow,
        AmbientOcclusion,
        Reflection,
        Transparency,
        SceneColor,
        ToneMapping,
        AntiAliasing,
        Overlay,
        ShadowRefinement,
        Deformation,
        BottomLevel,
        TopLevel,
        RaySurfaceCopy,
        Total, // Whole submission interval, independent of the per-pass samples.
        Count,
    };

    inline constexpr std::size_t kGpuPassCount = static_cast<std::size_t>(RhiGpuPass::Count);
    inline constexpr std::size_t kGpuTimestampCount = kGpuPassCount * 2;

    constexpr std::size_t GpuPassIndex(RhiGpuPass pass) noexcept
    {
        return static_cast<std::size_t>(pass);
    }

    enum class RhiCpuPass
    {
        Encode,
        RaySurfaceBuild,
        RaySurfaceUpload,
        Submit,
        Present,
        FenceWait,
        Count,
    };

    inline constexpr std::size_t kCpuPassCount = static_cast<std::size_t>(RhiCpuPass::Count);

    constexpr std::size_t CpuPassIndex(RhiCpuPass pass) noexcept
    {
        return static_cast<std::size_t>(pass);
    }

    enum class RaySurfaceRebuild
    {
        NotRequired,
        Initial,
        Capacity,
        Fragmentation,
    };

    // Steady-clock timestamps in nanoseconds. Zero denotes an unavailable marker.
    struct RhiFrameTimeline
    {
        static int64_t Now() noexcept
        {
            return std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count();
        }

        int64_t InputWaitStart = 0;
        int64_t InputWaitEnd = 0;
        int64_t GameStart = 0;
        int64_t HandoffStart = 0;
        int64_t HandoffEnd = 0;
        int64_t RenderStart = 0;
        int64_t EncodeStart = 0;
        int64_t SubmitStart = 0;
        int64_t SubmitEnd = 0;
        int64_t PresentStart = 0;
        int64_t PresentEnd = 0;
        int64_t GpuStart = 0;
        int64_t GpuEnd = 0;
    };

    enum class RhiFenceWait
    {
        NotRequired,
        SlotReuse,
        QueueLimit,
        Resize,
        Readback,
    };

    // Inclusive CPU intervals accumulated during one WindowRenderer recording.
    struct RhiRenderPreparation
    {
        std::optional<double> RecordFrameMs;
        std::optional<double> CacheCleanupMs;
        std::optional<double> MeshRecordMs;
        std::optional<double> MeshMissMs;
        std::optional<double> VertexExpansionMs;
        std::optional<double> VertexUpdateMs;
        std::optional<double> DrawCommandsMs;
        std::optional<double> PipelineCreateMs;
        std::optional<double> GraphicsPsoMs;
        std::optional<double> ComputePsoMs;
        std::optional<double> BufferCreateMs;
        std::optional<double> PipelineReleaseMs;
        std::optional<double> BufferReleaseMs;
        std::optional<double> RayColorAtlasMs;
        std::optional<double> TextureUploadMs;
        std::optional<double> UploadWaitMs;
        uint32_t MeshHits = 0;
        uint32_t MeshMisses = 0;
        uint32_t MeshEvictions = 0;
        uint32_t PipelinesCreated = 0;
        uint32_t PipelinesReleased = 0;
        uint32_t BuffersCreated = 0;
        uint32_t BufferReferencesReleased = 0;
        uint64_t BufferBytes = 0;
        uint64_t RayColorAtlasBytes = 0;
        uint32_t TextureUploads = 0;
        uint64_t TextureUploadBytes = 0;
    };

    struct RhiPixelReadback
    {
        double TotalMs = 0;
        double CopyMs = 0;
        uint64_t Bytes = 0;
    };

    struct RhiGpuTimings
    {
        bool IsSupported = true; // Per-pass counters; a backend may still provide Total without them.
        uint64_t SampleNumber = 0;
        // Empty means the pass did not execute (or a counter result was unavailable).
        std::array<std::optional<double>, kGpuPassCount> Milliseconds;
        // Render-thread intervals. Ray surface preparation and uploads are included in Encode.
        std::array<std::optional<double>, kCpuPassCount> CpuMilliseconds;
        uint64_t RaySurfaceUploadBytes = 0;
        uint64_t RaySurfaceStaticUploadBytes = 0;
        uint32_t RaySurfaceCapacityRows = 0;
        RaySurfaceRebuild SurfaceRebuild = RaySurfaceRebuild::NotRequired;
        uint32_t RayInstanceCount = 0; // D3D12 TLAS entries, including cached frames.
        // Static triangle streams consumed by newly built BLAS, excluding skinning.
        uint64_t StaticMeshBlasInputBytes = 0;
        uint32_t StaticMeshBlasBuilds = 0;
        uint64_t DynamicMeshUploadBytes = 0;
        uint32_t DynamicMeshInitializations = 0;
        uint32_t DynamicMeshComputeEdits = 0;
        uint32_t DynamicMeshBlasBuilds = 0;
        uint32_t DynamicMeshBlasRefits = 0;
        uint64_t FrameId = 0; // Per target, independent of profiler enablement.
        uint64_t WaitFence = 0;
        uint32_t QueueDepth = 0; // Unretired submissions including this frame at execute.
        RhiFenceWait WaitReason = RhiFenceWait::NotRequired;
        RhiFrameTimeline Timeline = {};
        std::optional<RhiRenderPreparation> Preparation;
        std::optional<RhiPixelReadback> PixelReadback;
        std::optional<double> RayCacheReplaceMs;
        std::optional<double> SlotReleaseMs;
    };

    // Native telemetry shared by the render worker and the editor owner thread.
    // Backends publish only completed GPU queries; reading never waits for GPU work.
    class RhiGpuProfiler final
    {
    public:
        void SetEnabled(bool enabled);
        bool IsEnabled() const noexcept;
        RhiGpuTimings Read() const;
        void Publish(RhiGpuTimings timings);

    private:
        int64_t m_enabledSince = 0;
        std::atomic<bool> m_enabled = false;
        mutable std::mutex m_mutex;
        RhiGpuTimings m_latest;
    };
}
