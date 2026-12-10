#pragma once

#include <array>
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
        R16Float,
        Rgba16Float,
        R32Float,
    };

    constexpr uint32_t TexturePixelBytes(RhiTextureFormat format) noexcept
    {
        switch (format)
        {
        case RhiTextureFormat::Rgba8Unorm:
        case RhiTextureFormat::Rgba8Srgb:
        case RhiTextureFormat::R32Float:
            return 4;
        case RhiTextureFormat::Rgba32Float:
            return 16;
        case RhiTextureFormat::R16Float:
            return 2;
        case RhiTextureFormat::Rgba16Float:
            return 8;
        }
        return 0;
    }

    struct RhiTextureDesc
    {
        uint32_t Width = 0;
        uint32_t Height = 0;
        std::span<const std::byte> Pixels;
        RhiTextureFormat Format = RhiTextureFormat::Rgba8Unorm;
        // Color attachment, written by a recorded texture or scene pass.
        bool RenderTarget = false;
        // Optimization hint for render-target clears. Does not initialize pixels.
        std::array<float, 4> OptimizedClearColor{};
    };

    struct RhiTextureRegion
    {
        uint32_t X = 0;
        uint32_t Y = 0;
        uint32_t Width = 0;
        uint32_t Height = 0;
        std::span<const std::byte> Pixels;
    };

    // Single-mip texture. Uploads consume tightly packed pixels synchronously.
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
        // Upload textures only; render-target contents are written through RhiFrame.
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
        friend class RhiPipeline;
        struct State;
        std::unique_ptr<State> m_state;
        const void* m_deviceIdentity = nullptr;
        RhiTextureFormat m_format = RhiTextureFormat::Rgba8Unorm;
        uint32_t m_width = 0;
        uint32_t m_height = 0;
        bool m_renderTarget = false;
    };
}
