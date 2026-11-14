#pragma once

#include <array>
#include <cstdint>
#include <memory>

namespace libe
{
    class RhiDevice;

    // Main-thread presentation bootstrap. The device and its window must outlive this object.
    class RhiSwapchain final
    {
    public:
        RhiSwapchain() noexcept;
        ~RhiSwapchain() noexcept;
        RhiSwapchain(const RhiSwapchain&) = delete;
        RhiSwapchain& operator=(const RhiSwapchain&) = delete;
        RhiSwapchain(RhiSwapchain&&) = delete;
        RhiSwapchain& operator=(RhiSwapchain&&) = delete;

        void Initialize(RhiDevice& device);
        void ClearAndPresent(uint32_t width, uint32_t height, const std::array<float, 4>& color);
        void Shutdown() noexcept;

    private:
        struct State;
        std::unique_ptr<State> m_state;
    };
}
