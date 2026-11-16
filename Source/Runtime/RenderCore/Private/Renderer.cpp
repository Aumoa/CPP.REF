#include "Renderer.h"
#include "TriangleVertex.h"
#include "TrianglePixel.h"
#include <stdexcept>

namespace libe
{
    void Renderer::Initialize(const WindowSurface& surface, std::span<const RhiVertex> vertices)
    {
        if (vertices.size() != 3)
        {
            throw std::invalid_argument("The diagnostic renderer requires three vertices.");
        }

        try
        {
            m_device.Initialize(surface);
            m_swapchain.Initialize(m_device);
            const RhiGraphicsDesc graphics
            {
                vertices, std::as_bytes(std::span(shaders::kTriangleVertex)),
                std::as_bytes(std::span(shaders::kTrianglePixel)),
            };
            m_swapchain.InitializeGraphics(graphics);
        }
        catch (...)
        {
            Shutdown();
            throw;
        }
    }

    void Renderer::Render(const RenderFrame& frame)
    {
        if (!frame.Triangle)
        {
            m_swapchain.ClearAndPresent(frame.Width, frame.Height, frame.ClearColor);
            return;
        }

        const auto& triangle = *frame.Triangle;
        const auto matrix = triangle.LocalToWorld * triangle.ViewProjection;
        RhiDrawCommand draw
        {
            .LocalToClip =
            {
            },
            .VertexCount = 3,
            .Viewport = triangle.Viewport,
        };
        for (std::size_t row = 0; row < 4; ++row)
        {
            for (std::size_t column = 0; column < 4; ++column)
            {
                draw.LocalToClip[row * 4 + column] = matrix[row][column];
            }
        }

        m_swapchain.DrawAndPresent(frame.Width, frame.Height, frame.ClearColor, draw);
    }

    void Renderer::Shutdown() noexcept
    {
        m_swapchain.Shutdown();
        m_device.Shutdown();
    }
}
