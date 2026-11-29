#pragma once

#include "SlateLayout.h"
#include <algorithm>

namespace libe
{
    struct SlatePoint
    {
        float X = 0;
        float Y = 0;

        bool operator==(const SlatePoint&) const noexcept = default;
    };

    inline SlateRect IntersectSlateRects(const SlateRect& first, const SlateRect& second) noexcept
    {
        const float left = std::max(first.X, second.X);
        const float top = std::max(first.Y, second.Y);
        return SlateRect
        {
            left, top,
            std::max(0.0f, std::min(first.X + first.Width, second.X + second.Width) - left),
            std::max(0.0f, std::min(first.Y + first.Height, second.Y + second.Height) - top),
        };
    }

    // Local sizes are logical units. Origin and clipping are output pixels.
    // Scale must be finite and positive.
    struct SlateGeometry
    {
        SlateSize LocalSize;
        SlatePoint Origin;
        float Scale = 1;
        SlateRect ClipRect;

        bool operator==(const SlateGeometry&) const noexcept = default;

        SlatePoint LocalToRoot(SlatePoint point) const noexcept
        {
            return SlatePoint
            {
                Origin.X + point.X * Scale, Origin.Y + point.Y * Scale,
            };
        }

        SlatePoint RootToLocal(SlatePoint point) const noexcept
        {
            return SlatePoint
            {
                (point.X - Origin.X) / Scale, (point.Y - Origin.Y) / Scale,
            };
        }

        SlateRect LocalToRoot(const SlateRect& rect) const noexcept
        {
            const auto origin = LocalToRoot(SlatePoint
            {
                rect.X, rect.Y,
            });
            return SlateRect
            {
                origin.X, origin.Y, rect.Width * Scale, rect.Height * Scale,
            };
        }

        SlateRect GetRootBounds() const noexcept
        {
            return SlateRect
            {
                Origin.X, Origin.Y, LocalSize.Width * Scale, LocalSize.Height * Scale,
            };
        }

        SlateRect GetVisibleBounds() const noexcept
        {
            return IntersectSlateRects(GetRootBounds(), ClipRect);
        }

        bool Contains(SlatePoint point) const noexcept
        {
            return GetVisibleBounds().Contains(point.X, point.Y);
        }

        SlateGeometry MakeChild(const SlateRect& localBounds) const noexcept
        {
            return SlateGeometry
            {
                .LocalSize =
                {
                    localBounds.Width, localBounds.Height,
                },
                .Origin = LocalToRoot(SlatePoint
                {
                    localBounds.X, localBounds.Y,
                }),
                .Scale = Scale,
                .ClipRect = GetVisibleBounds(),
            };
        }
    };
}
