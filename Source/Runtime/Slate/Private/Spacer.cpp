#include "Spacer.h"
#include <cmath>
#include <stdexcept>

namespace libe
{
    void Spacer::SetSize(float width, float height)
    {
        if (!std::isfinite(width) || !std::isfinite(height) || width < 0 || height < 0)
        {
            throw std::invalid_argument("Spacer size must be finite and nonnegative.");
        }

        const SlateSize size
        {
            width, height,
        };
        if (m_size != size)
        {
            m_size = size;
            InvalidateLayout();
        }
    }

    SlateSize Spacer::MeasureContent() noexcept
    {
        return m_size;
    }
}
