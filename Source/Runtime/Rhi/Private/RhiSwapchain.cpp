#include <RhiSwapchain.h>

#include <cmath>
#include <limits>
#include <stdexcept>

namespace libe
{
    void RhiSwapchain::InitializeGraphics(const RhiGraphicsDesc& desc)
    {
        if (m_vertexCount != 0)
        {
            throw std::logic_error("Graphics resources are already initialized.");
        }

        if (desc.Vertices.empty() || desc.Vertices.size_bytes() > std::numeric_limits<uint32_t>::max() ||
            desc.VertexShader.empty() || desc.PixelShader.empty() ||
            desc.VertexShader.size_bytes() % 4 != 0 || desc.PixelShader.size_bytes() % 4 != 0 ||
            desc.VertexEntryPoint.empty() || desc.PixelEntryPoint.empty() ||
            desc.VertexEntryPoint.find('\0') != std::string_view::npos ||
            desc.PixelEntryPoint.find('\0') != std::string_view::npos)
        {
            throw std::invalid_argument("Valid vertices and compiled vertex/pixel shaders are required.");
        }

        CreateGraphics(desc);
        m_vertexCount = static_cast<uint32_t>(desc.Vertices.size());
    }

    void RhiSwapchain::DrawAndPresent(uint32_t width, uint32_t height,
        const std::array<float, 4>& color, const RhiDrawCommand& draw)
    {
        if (m_vertexCount == 0)
        {
            throw std::logic_error("Graphics resources are not initialized.");
        }

        if (draw.VertexCount == 0 || draw.VertexCount % 3 != 0 || draw.FirstVertex > m_vertexCount ||
            draw.VertexCount > m_vertexCount - draw.FirstVertex)
        {
            throw std::invalid_argument("Triangle-list draw is outside the vertex buffer.");
        }

        for (auto value : draw.LocalToClip)
        {
            if (!std::isfinite(value))
            {
                throw std::invalid_argument("Draw matrix must be finite.");
            }
        }

        if (width == 0 || height == 0)
        {
            return;
        }

        if (!draw.Viewport.Fits(width, height))
        {
            throw std::invalid_argument("Draw viewport is empty or outside the render target.");
        }

        Present(width, height, color, &draw);
    }

    void RhiSwapchain::ClearAndPresent(uint32_t width, uint32_t height, const std::array<float, 4>& color)
    {
        Present(width, height, color, nullptr);
    }
}
