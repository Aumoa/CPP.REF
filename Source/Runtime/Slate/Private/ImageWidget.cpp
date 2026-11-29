#include "ImageWidget.h"
#include "RhiTexture.h"
#include <stdexcept>
#include <utility>
namespace libe
{
    void ImageWidget::AppendDraws(std::vector<SlateColorRect>& draws) const
    {
        const auto bounds = GetBounds();
        draws.push_back(Paint(static_cast<uint32_t>(bounds.X), static_cast<uint32_t>(bounds.Y)));
    }

    ImageWidget::ImageWidget(std::shared_ptr<RhiTexture> texture, uint32_t width, uint32_t height)
        : m_texture(std::move(texture)), m_width(width), m_height(height)
    {
        if (!m_texture || !m_texture->IsInitialized())
        {
            throw std::invalid_argument("ImageWidget requires an initialized texture.");
        }
    }
    SlateSize ImageWidget::MeasureContent() noexcept
    {
        return SlateSize
        {
            static_cast<float>(m_width), static_cast<float>(m_height),
        };
    }

    void ImageWidget::Paint(SlatePaintContext& context) const
    {
        context.AddRect(GetGeometry(), SlateRect
        {
            0, 0, static_cast<float>(m_width), static_cast<float>(m_height),
        }, Paint(0, 0));
    }

    SlateColorRect ImageWidget::Paint(uint32_t x, uint32_t y) const noexcept
    {
        return SlateColorRect
        {
            .X = x,
            .Y = y,
            .Width = m_width,
            .Height = m_height,
            .Color =
            {
                1, 1, 1, 1,
            },
            .Texture = m_texture,
        };
    }
}
