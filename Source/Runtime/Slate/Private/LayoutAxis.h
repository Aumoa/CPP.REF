#pragma once

#include "SlateLayout.h"

namespace libe::slate
{
    class LayoutAxis
    {
    public:
        explicit LayoutAxis(bool horizontal) noexcept
            : m_horizontal(horizontal)
        {
        }

        float Main(SlateSize size) const noexcept
        {
            return Main(size.Width, size.Height);
        }

        float Main(float width, float height) const noexcept
        {
            return m_horizontal ? width : height;
        }

        float Cross(SlateSize size) const noexcept
        {
            return m_horizontal ? size.Height : size.Width;
        }

        float Position(float x, float y) const noexcept
        {
            return m_horizontal ? x : y;
        }

        SlateSize Size(float main, float cross) const noexcept
        {
            if (m_horizontal)
            {
                return SlateSize
                {
                    main, cross,
                };
            }

            return SlateSize
            {
                cross, main,
            };
        }

        SlateRect Slice(const SlateRect& bounds, float offset, float length) const noexcept
        {
            if (m_horizontal)
            {
                return SlateRect
                {
                    bounds.X + offset, bounds.Y, length, bounds.Height,
                };
            }

            return SlateRect
            {
                bounds.X, bounds.Y + offset, bounds.Width, length,
            };
        }

    private:
        bool m_horizontal;
    };
}
