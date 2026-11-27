#include "RhiSwapchain.h"
#include "RhiTexture.h"
#include <cmath>
#include <limits>
#include <stdexcept>

namespace libe
{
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
        check(m_recording);

        if (!draw.Pipeline || !draw.Pipeline->m_state ||
            draw.Pipeline->m_deviceIdentity != m_deviceIdentity)
        {
            throw std::logic_error("Draw requires an initialized pipeline from this device.");
        }
        if (draw.Pipeline->m_samplesTexture != static_cast<bool>(draw.Texture))
        {
            throw std::logic_error("Texture binding does not match the pipeline contract.");
        }
        if (draw.Texture && (!draw.Texture->IsInitialized() || draw.Texture->m_deviceIdentity != m_deviceIdentity))
        {
            throw std::logic_error("Draw texture must belong to the same device.");
        }
        const auto count = draw.Pipeline->m_vertexCount;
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
        try
        {
            PresentNative(m_width, m_height, m_clearColor, m_commands);
        }
        catch (...)
        {
            m_commands.clear();
            throw;
        }
        m_commands.clear();
    }

    void RhiSwapchain::CancelFrame() noexcept
    {
        m_commands.clear();
        m_recording = false;
    }
}
