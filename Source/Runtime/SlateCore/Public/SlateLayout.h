#pragma once

namespace libe
{
    struct SlateSize
    {
        float Width = 0;
        float Height = 0;

        bool operator==(const SlateSize&) const noexcept = default;
    };

    struct SlateRect
    {
        float X = 0;
        float Y = 0;
        float Width = 0;
        float Height = 0;

        bool operator==(const SlateRect&) const noexcept = default;

        bool Contains(float x, float y) const noexcept
        {
            return x >= X && y >= Y && x < X + Width && y < Y + Height;
        }
    };
}
