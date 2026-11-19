#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace libe
{
    class RhiDevice;

    struct RhiTextureDesc
    {
        uint32_t Width = 0;
        uint32_t Height = 0;
        std::span<const std::byte> Pixels;
    };

    // Immutable RGBA8 UNORM texture. Initialize synchronously consumes tightly packed pixels.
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
        bool IsInitialized() const noexcept
        {
            return m_state != nullptr;
        }

    private:
        friend class RhiSwapchain;
        struct State;
        std::unique_ptr<State> m_state;
        const void* m_deviceIdentity = nullptr;
    };
}
