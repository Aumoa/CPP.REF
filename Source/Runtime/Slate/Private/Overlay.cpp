#include "Overlay.h"
#include <algorithm>

namespace libe
{
    SlateSize Overlay::MeasureContent() noexcept
    {
        SlateSize desired;
        const auto count = GetChildCount();
        for (std::size_t index = 0; index < count; ++index)
        {
            const auto size = GetChild(index)->Measure();
            desired.Width = std::max(desired.Width, size.Width);
            desired.Height = std::max(desired.Height, size.Height);
        }

        return desired;
    }

    void Overlay::ArrangeChildren(const SlateRect& bounds) noexcept
    {
        const auto count = GetChildCount();
        for (std::size_t index = 0; index < count; ++index)
        {
            GetChild(index)->Arrange(bounds);
        }
    }
}
