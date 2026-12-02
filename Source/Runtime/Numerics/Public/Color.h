#pragma once

#include "Vector.h"
#include <array>
#include <cmath>

namespace libe
{
    // Linear-light RGB with straight alpha. Values are not clamped (HDR is supported).
    template<std::floating_point T = float>
    struct Color
    {
        T R = T(0);
        T G = T(0);
        T B = T(0);
        T A = T(0);

        constexpr Color() noexcept = default;

        constexpr Color(T red, T green, T blue, T alpha = T(1)) noexcept
            : R(red)
            , G(green)
            , B(blue)
            , A(alpha)
        {
        }

        explicit constexpr Color(const Vector4<T>& value) noexcept
            : Color(value[0], value[1], value[2], value[3])
        {
        }

        constexpr bool operator==(const Color&) const noexcept = default;

        constexpr Vector4<T> ToVector() const noexcept
        {
            return Vector4<T>(R, G, B, A);
        }

        constexpr std::array<T, 4> ToArray() const noexcept
        {
            return std::array<T, 4>
            {
                R,
                G,
                B,
                A,
            };
        }

        constexpr Color WithAlpha(T alpha) const noexcept
        {
            return Color(R, G, B, alpha);
        }

        static constexpr Color Transparent() noexcept
        {
            return Color();
        }

        static constexpr Color Black() noexcept
        {
            return Color(T(0), T(0), T(0));
        }

        static constexpr Color White() noexcept
        {
            return Color(T(1), T(1), T(1));
        }

        constexpr Color operator+(const Color& right) const noexcept
        {
            return Color(R + right.R, G + right.G, B + right.B, A + right.A);
        }

        constexpr Color operator-(const Color& right) const noexcept
        {
            return Color(R - right.R, G - right.G, B - right.B, A - right.A);
        }

        constexpr Color operator*(const Color& right) const noexcept
        {
            return Color(R * right.R, G * right.G, B * right.B, A * right.A);
        }

        // Arithmetic affects all four channels, including alpha.
        constexpr Color operator*(T scalar) const noexcept
        {
            return Color(R * scalar, G * scalar, B * scalar, A * scalar);
        }

        friend constexpr Color operator*(T scalar, const Color& value) noexcept
        {
            return value * scalar;
        }

        // Unclamped interpolation: values outside [0, 1] extrapolate.
        static constexpr Color Lerp(const Color& from, const Color& to, T amount) noexcept
        {
            return from + (to - from) * amount;
        }

        // Encoded RGB is converted explicitly; alpha is always linear and unchanged.
        static Color FromSrgb(const Color& encoded) noexcept
        {
            return Color(DecodeSrgb(encoded.R), DecodeSrgb(encoded.G), DecodeSrgb(encoded.B), encoded.A);
        }

        // The returned RGB channels are encoded values for an sRGB boundary.
        Color ToSrgb() const noexcept
        {
            return Color(EncodeSrgb(R), EncodeSrgb(G), EncodeSrgb(B), A);
        }

    private:
        static T DecodeSrgb(T value) noexcept
        {
            return value <= T(0.04045)
                ? value / T(12.92)
                : std::pow((value + T(0.055)) / T(1.055), T(2.4));
        }

        static T EncodeSrgb(T value) noexcept
        {
            return value <= T(0.0031308)
                ? value * T(12.92)
                : T(1.055) * std::pow(value, T(1) / T(2.4)) - T(0.055);
        }
    };

    using Colorf = Color<float>;
}
