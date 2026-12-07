#include "CanvasPanel.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace libe
{
    void CanvasPanel::SetSlot(const SharedRef<Widget>& child, float x, float y, float width, float height)
    {
        if (!std::isfinite(x) || !std::isfinite(y) ||
            (!std::isfinite(width) || (width < 0 && width != -1)) ||
            (!std::isfinite(height) || (height < 0 && height != -1)))
        {
            throw std::invalid_argument("Canvas slots require finite coordinates and nonnegative sizes, or -1 for auto size.");
        }

        SetChildLayout(*child, SlateRect
        {
            x, y, width, height,
        });
    }

    SlateRect CanvasPanel::GetSlotBounds(std::size_t index, SlateSize desired) const noexcept
    {
        if (const auto* slot = GetChildLayout<SlateRect>(index))
        {
            return SlateRect
            {
                slot->X, slot->Y,
                slot->Width < 0 ? desired.Width : slot->Width,
                slot->Height < 0 ? desired.Height : slot->Height,
            };
        }
        return SlateRect
        {
            0, 0, desired.Width, desired.Height,
        };
    }

    SlateSize CanvasPanel::MeasureContent() noexcept
    {
        SlateSize desired;
        for (std::size_t index = 0; index < GetChildCount(); ++index)
        {
            const auto slot = GetSlotBounds(index, GetChild(index)->Measure());
            desired.Width = std::max(desired.Width, slot.X + slot.Width);
            desired.Height = std::max(desired.Height, slot.Y + slot.Height);
        }
        return desired;
    }

    void CanvasPanel::ArrangeChildren(const SlateRect& bounds) noexcept
    {
        for (std::size_t index = 0; index < GetChildCount(); ++index)
        {
            auto* child = GetChild(index);
            auto slot = GetSlotBounds(index, child->GetDesiredSize());
            slot.X += bounds.X;
            slot.Y += bounds.Y;
            child->Arrange(slot);
        }
    }
}
