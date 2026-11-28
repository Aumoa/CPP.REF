#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace libe
{
    class RhiDevice;

    enum class RhiTextureFormat
    {
        Rgba8Unorm,
        Rgba8Srgb,
        Rgba32Float,
    };

    struct RhiTextureDesc
    {
        uint32_t Width = 0;
        uint32_t Height = 0;
        std::span<const std::byte> Pixels;
        RhiTextureFormat Format = RhiTextureFormat::Rgba8Unorm;
    };

    struct RhiTextureRegion
    {
        uint32_t X = 0;
        uint32_t Y = 0;
        uint32_t Width = 0;
        uint32_t Height = 0;
        std::span<const std::byte> Pixels;
    };

    // Single-mip RGBA8 linear/sRGB or RGBA32 float texture. Uploads consume tightly packed pixels synchronously.
    // Main-thread only; queued draws observe the latest pixels at submission, not a snapshot.
    class RhiTexture final
    {
    public:
        RhiTexture() noexcept;
        ~RhiTexture() noexcept;
        RhiTexture(const RhiTexture&) = delete;
        RhiTexture& operator=(const RhiTexture&) = delete;
        RhiTexture(RhiTexture&&) = delete;
        RhiTexture& operator=(RhiTexture&&) = delete;

        void Initialize(RhiDevice& device, const RhiTextureDesc& desc);
        void Update(const RhiTextureRegion& region);
        bool IsInitialized() const noexcept
        {
            return m_state != nullptr;
        }


    private:
        friend class RhiSwapchain;
        friend class D3d12FrameTarget;
        friend struct VulkanFrameTarget;
        friend struct MetalFrameEncoder;
        friend class RhiFrame;
        struct State;
        std::unique_ptr<State> m_state;
        const void* m_deviceIdentity = nullptr;
    };
}
