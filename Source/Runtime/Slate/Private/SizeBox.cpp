#include "SizeBox.h"
#include <cmath>
#include <stdexcept>

namespace libe
{
    SizeBox::SizeBox() noexcept : Panel(1)
    {
    }

    void SizeBox::SetSizeOverride(float width, float height)
    {
        if ((!std::isfinite(width) || (width < 0 && width != -1)) ||
            (!std::isfinite(height) || (height < 0 && height != -1)))
        {
            throw std::invalid_argument("SizeBox overrides must be finite and nonnegative, or -1 for the desired size.");
        }

        const SlateSize size
        {
            width, height,
        };
        if (m_sizeOverride != size)
        {
            m_sizeOverride = size;
            InvalidateLayout();
        }
    }

    SlateSize SizeBox::MeasureContent() noexcept
    {
        auto* child = GetChild(0);
        const auto desired = child ? child->Measure() : SlateSize();
        return SlateSize
        {
            m_sizeOverride.Width < 0 ? desired.Width : m_sizeOverride.Width,
            m_sizeOverride.Height < 0 ? desired.Height : m_sizeOverride.Height,
        };
    }

    void SizeBox::ArrangeChildren(const SlateRect& bounds) noexcept
    {
        if (auto* child = GetChild(0))
        {
            child->Arrange(bounds);
        }
    }
}
