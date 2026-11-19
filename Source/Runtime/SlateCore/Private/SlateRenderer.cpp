#include "SlateRenderer.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace libe
{
    std::vector<SlatePreparedDraw> SlateRenderer::Prepare(uint32_t width, uint32_t height,
        std::span<const SlateColorRect> rectangles)
    {
        std::vector<SlatePreparedDraw> draws;
        if (width == 0 || height == 0)
        {
            return draws;
        }

        draws.reserve(rectangles.size());
        for (const auto& rect : rectangles)
        {
            if (rect.X >= width || rect.Y >= height || rect.Width == 0 || rect.Height == 0)
            {
                continue;
            }
            if (width > static_cast<uint32_t>(std::numeric_limits<int32_t>::max()) ||
                height > static_cast<uint32_t>(std::numeric_limits<int32_t>::max()))
            {
                throw std::invalid_argument("Slate viewport exceeds the supported range.");
            }
            for (const float channel : rect.Color)
            {
                if (!std::isfinite(channel))
                {
                    throw std::invalid_argument("Slate draw colors must be finite.");
                }
            }

            const auto right = rect.X + std::min(rect.Width, width - rect.X);
            const auto bottom = rect.Y + std::min(rect.Height, height - rect.Y);
            draws.push_back(SlatePreparedDraw
            {
                .Constants =
                {
                    2.0f * static_cast<float>(rect.X) / static_cast<float>(width) - 1.0f,
                    1.0f - 2.0f * static_cast<float>(rect.Y) / static_cast<float>(height),
                    2.0f * static_cast<float>(right) / static_cast<float>(width) - 1.0f,
                    1.0f - 2.0f * static_cast<float>(bottom) / static_cast<float>(height),
                    rect.Color[0], rect.Color[1], rect.Color[2], rect.Color[3],
                    0.0f, 0.0f, static_cast<float>(right - rect.X) / rect.Width,
                    static_cast<float>(bottom - rect.Y) / rect.Height,
                },
                .Texture = rect.Texture,
            });
        }
        return draws;
    }
}
