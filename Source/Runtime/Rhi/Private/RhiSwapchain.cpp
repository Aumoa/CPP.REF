#include "RhiSwapchain.h"
#include <cmath>
#include <limits>
#include <stdexcept>

namespace libe
{
    RhiPipelineId RhiSwapchain::CreatePipeline(const RhiPipelineDesc& desc)
    {
        if (m_recording || desc.Vertices.size_bytes() > std::numeric_limits<uint32_t>::max() ||
            m_vertexCounts.size() >= std::numeric_limits<uint32_t>::max() ||
            desc.VertexShader.empty() || desc.PixelShader.empty() ||
            desc.VertexShader.size_bytes() % 4 != 0 || desc.PixelShader.size_bytes() % 4 != 0 ||
            desc.VertexEntryPoint.empty() || desc.PixelEntryPoint.empty() ||
            desc.VertexEntryPoint.find('\0') != std::string_view::npos ||
            desc.PixelEntryPoint.find('\0') != std::string_view::npos)
        {
            throw std::invalid_argument("Invalid graphics pipeline description.");
        }
        m_vertexCounts.reserve(m_vertexCounts.size() + 1);
        CreateNativePipeline(desc);
        const auto index = static_cast<uint32_t>(m_vertexCounts.size());
        m_vertexCounts.push_back(static_cast<uint32_t>(desc.Vertices.size()));
        return RhiPipelineId
        {
            .Owner = this,
            .Generation = m_generation,
            .Index = index,
        };
    }

    void RhiSwapchain::DestroyPipeline(RhiPipelineId pipeline)
    {
        if (!m_state || m_recording || pipeline.Owner != this || pipeline.Generation != m_generation ||
            pipeline.Index >= m_vertexCounts.size() ||
            m_vertexCounts[pipeline.Index] == std::numeric_limits<uint32_t>::max())
        {
            throw std::logic_error("DestroyPipeline requires a live pipeline outside a frame.");
        }

        DestroyNativePipeline(pipeline.Index);
        m_vertexCounts[pipeline.Index] = std::numeric_limits<uint32_t>::max();
    }

    void RhiSwapchain::BeginFrame(uint32_t width, uint32_t height, const std::array<float, 4>& clearColor)
    {
        if (!m_state || m_recording || width == 0 || height == 0)
        {
            throw std::logic_error("A fresh nonempty frame and initialized swapchain are required.");
        }
        m_commands.clear();
        m_width = width;
        m_height = height;
        m_clearColor = clearColor;
        m_recording = true;
    }

    void RhiSwapchain::Draw(const RhiDrawCommand& draw)
    {
        if (!m_recording || draw.Pipeline.Owner != this || draw.Pipeline.Generation != m_generation ||
            draw.Pipeline.Index >= m_vertexCounts.size() ||
            m_vertexCounts[draw.Pipeline.Index] == std::numeric_limits<uint32_t>::max())
        {
            throw std::logic_error("Draw requires an active frame and a valid pipeline.");
        }
        const auto count = m_vertexCounts[draw.Pipeline.Index];
        if (draw.VertexCount == 0 || draw.VertexCount % 3 != 0 || draw.ConstantCount > draw.Constants.size() ||
            (count != 0 && (draw.FirstVertex > count || draw.VertexCount > count - draw.FirstVertex)) ||
            !draw.Viewport.Fits(m_width, m_height) ||
            draw.Viewport.X + draw.Viewport.Width > static_cast<uint32_t>(std::numeric_limits<int32_t>::max()) ||
            draw.Viewport.Y + draw.Viewport.Height > static_cast<uint32_t>(std::numeric_limits<int32_t>::max()))
        {
            throw std::invalid_argument("Invalid triangle draw or viewport.");
        }
        for (uint32_t i = 0; i < draw.ConstantCount; ++i)
        {
            if (!std::isfinite(draw.Constants[i]))
            {
                throw std::invalid_argument("Draw constants must be finite.");
            }
        }
        m_commands.push_back(draw);
    }

    void RhiSwapchain::Present()
    {
        if (!m_recording)
        {
            throw std::logic_error("Present requires an active frame.");
        }
        m_recording = false;
        PresentNative(m_width, m_height, m_clearColor, m_commands);
    }

    void RhiSwapchain::CancelFrame() noexcept
    {
        m_commands.clear();
        m_recording = false;
    }
}
