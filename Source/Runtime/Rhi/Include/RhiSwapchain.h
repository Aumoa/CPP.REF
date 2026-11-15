#pragma once

#include <RhiViewport.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>

namespace libe
{
    class RhiDevice;

    // Initial graphics contract: float3 position/color, triangle list, no depth/blend.
    struct RhiVertex
    {
        std::array<float, 3> Position;
        std::array<float, 3> Color;
    };

    struct RhiGraphicsDesc
    {
        std::span<const RhiVertex> Vertices;
        std::span<const std::byte> VertexShader;
        std::span<const std::byte> PixelShader;
        std::string_view VertexEntryPoint = "VertexMain";
        std::string_view PixelEntryPoint = "PixelMain";
    };

    struct RhiDrawCommand
    {
        // Row-major, row vectors. Uploaded verbatim to the vertex shader.
        std::array<float, 16> LocalToClip;
        uint32_t FirstVertex = 0;
        uint32_t VertexCount = 0;
        RhiViewport Viewport;
    };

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

        // Copies immutable vertex/shader data; caller spans need only survive this call.
        void InitializeGraphics(const RhiGraphicsDesc& desc);
        void DrawAndPresent(uint32_t width, uint32_t height, const std::array<float, 4>& color,
            const RhiDrawCommand& draw);
        void ClearAndPresent(uint32_t width, uint32_t height, const std::array<float, 4>& color);
        void Shutdown() noexcept;

    private:
        void CreateGraphics(const RhiGraphicsDesc& desc);
        void Present(uint32_t width, uint32_t height, const std::array<float, 4>& color,
            const RhiDrawCommand* draw);

        struct State;
        std::unique_ptr<State> m_state;
        uint32_t m_vertexCount = 0;
    };
}
