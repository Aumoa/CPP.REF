#include "Overlay.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace libe
{
    namespace
    {
        struct OverlaySlot
        {
            SlateAlignment Horizontal = SlateAlignment::Fill;
            SlateAlignment Vertical = SlateAlignment::Fill;
            float HorizontalPadding = 0;
            float VerticalPadding = 0;

            bool operator==(const OverlaySlot&) const noexcept = default;
        };

        std::pair<float, float> Align(float space, float desired, float padding, SlateAlignment alignment) noexcept
        {
            padding = std::min(padding, space * 0.5f);
            const float inner = space - 2 * padding;
            const float size = alignment == SlateAlignment::Fill ? inner : std::min(inner, desired);
            if (alignment == SlateAlignment::End)
            {
                padding += inner - size;
            }
            else if (alignment == SlateAlignment::Center)
            {
                padding += (inner - size) * 0.5f;
            }
            return std::pair
            {
                padding, size,
            };
        }
    }

    void Overlay::SetSlot(const SharedRef<Widget>& child, SlateAlignment horizontal, SlateAlignment vertical,
        float horizontalPadding, float verticalPadding)
    {
        if (!std::isfinite(horizontalPadding) || !std::isfinite(verticalPadding) ||
            horizontalPadding < 0 || verticalPadding < 0)
        {
            throw std::invalid_argument("Overlay padding must be finite and nonnegative.");
        }
        SetChildLayout(*child, OverlaySlot
        {
            horizontal, vertical, horizontalPadding, verticalPadding,
        });
    }

    SlateSize Overlay::MeasureContent() noexcept
    {
        SlateSize desired;
        const auto count = GetChildCount();
        for (std::size_t index = 0; index < count; ++index)
        {
            auto size = GetChild(index)->Measure();
            if (const auto* slot = GetChildLayout<OverlaySlot>(index))
            {
                size.Width += 2 * slot->HorizontalPadding;
                size.Height += 2 * slot->VerticalPadding;
            }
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
            auto* child = GetChild(index);
            const auto* slot = GetChildLayout<OverlaySlot>(index);
            if (!slot)
            {
                child->Arrange(bounds);
                continue;
            }

            const auto size = child->GetDesiredSize();
            const auto [x, width] = Align(bounds.Width, size.Width, slot->HorizontalPadding, slot->Horizontal);
            const auto [y, height] = Align(bounds.Height, size.Height, slot->VerticalPadding, slot->Vertical);
            child->Arrange(SlateRect
            {
                bounds.X + x, bounds.Y + y, width, height,
            });
        }
    }
}
