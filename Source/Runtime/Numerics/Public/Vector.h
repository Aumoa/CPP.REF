#pragma once

#include "Detail/Simd.h"

#include <array>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <stdexcept>

namespace libe
{
    template<std::floating_point T, std::size_t N>
        requires (N > 0)
    struct Vector
    {
        std::array<T, N> Values = std::array<T, N>();

        constexpr Vector() noexcept = default;

        explicit constexpr Vector(T scalar) noexcept
        {
            Values.fill(scalar);
        }

        template<class... Elements>
            requires (sizeof...(Elements) == N && N > 1 && (std::convertible_to<Elements, T> && ...))
        constexpr Vector(Elements... elements) noexcept
            : Values
            {
                static_cast<T>(elements)...
            }
        {
        }

        constexpr T& operator[](std::size_t index) noexcept
        {
            return Values[index];
        }

        constexpr const T& operator[](std::size_t index) const noexcept
        {
            return Values[index];
        }

        constexpr bool operator==(const Vector&) const noexcept = default;

        constexpr Vector operator-() const noexcept
        {
            return *this * T(-1);
        }

        constexpr Vector& operator+=(const Vector& other) noexcept
        {
            if constexpr (N == 3 || N == 4)
            {
                *this = *this + other;
            }
            else
            {
                for (std::size_t index = 0; index < N; ++index)
                {
                    Values[index] += other[index];
                }
            }

            return *this;
        }

        constexpr Vector& operator-=(const Vector& other) noexcept
        {
            if constexpr (N == 3 || N == 4)
            {
                *this = *this - other;
            }
            else
            {
                for (std::size_t index = 0; index < N; ++index)
                {
                    Values[index] -= other[index];
                }
            }

            return *this;
        }

        constexpr Vector& operator*=(T scalar) noexcept
        {
            if constexpr (N == 3 || N == 4)
            {
                *this = *this * scalar;
            }
            else
            {
                for (T& value : Values)
                {
                    value *= scalar;
                }
            }

            return *this;
        }

        constexpr Vector& operator/=(T scalar)
        {
            if (scalar == T(0))
            {
                throw std::domain_error("Cannot divide a vector by zero.");
            }

            if constexpr (N == 3 || N == 4)
            {
                *this = *this / scalar;
            }
            else
            {
                for (T& value : Values)
                {
                    value /= scalar;
                }
            }

            return *this;
        }

        friend constexpr Vector operator+(Vector left, const Vector& right) noexcept
        {
            if constexpr (N == 3)
            {
                return Vector(left[0] + right[0], left[1] + right[1], left[2] + right[2]);
            }
            else if constexpr (N == 4)
            {
                return Vector(left[0] + right[0], left[1] + right[1], left[2] + right[2], left[3] + right[3]);
            }
            else
            {
                return left += right;
            }
        }

        friend constexpr Vector operator-(Vector left, const Vector& right) noexcept
        {
            if constexpr (N == 3)
            {
                return Vector(left[0] - right[0], left[1] - right[1], left[2] - right[2]);
            }
            else if constexpr (N == 4)
            {
                return Vector(left[0] - right[0], left[1] - right[1], left[2] - right[2], left[3] - right[3]);
            }
            else
            {
                return left -= right;
            }
        }

        friend constexpr Vector operator*(Vector vector, T scalar) noexcept
        {
            if constexpr (N == 3)
            {
                return Vector(vector[0] * scalar, vector[1] * scalar, vector[2] * scalar);
            }
            else if constexpr (N == 4)
            {
                return Vector(vector[0] * scalar, vector[1] * scalar, vector[2] * scalar, vector[3] * scalar);
            }
            else
            {
                return vector *= scalar;
            }
        }

        friend constexpr Vector operator*(T scalar, Vector vector) noexcept
        {
            return vector * scalar;
        }

        // Component-wise multiplication, used for non-uniform scale.
        friend constexpr Vector operator*(Vector left, const Vector& right) noexcept
        {
            if constexpr (N == 3)
            {
                return Vector(left[0] * right[0], left[1] * right[1], left[2] * right[2]);
            }
            else if constexpr (N == 4)
            {
                return Vector(left[0] * right[0], left[1] * right[1], left[2] * right[2], left[3] * right[3]);
            }
            else
            {
                for (std::size_t index = 0; index < N; ++index)
                {
                    left[index] *= right[index];
                }

                return left;
            }
        }

        friend constexpr Vector operator/(Vector vector, T scalar)
        {
            if (scalar == T(0))
            {
                throw std::domain_error("Cannot divide a vector by zero.");
            }

            if constexpr (N == 3)
            {
                return Vector(vector[0] / scalar, vector[1] / scalar, vector[2] / scalar);
            }
            else if constexpr (N == 4)
            {
                return Vector(vector[0] / scalar, vector[1] / scalar, vector[2] / scalar, vector[3] / scalar);
            }
            else
            {
                return vector /= scalar;
            }
        }

        static constexpr T Dot(const Vector& left, const Vector& right) noexcept
        {
            T result = 0;
            for (std::size_t index = 0; index < N; ++index)
            {
                result += left[index] * right[index];
            }

            return result;
        }

        static constexpr Vector Cross(const Vector& left, const Vector& right) noexcept requires (N == 3)
        {
            return Vector(
                left[1] * right[2] - left[2] * right[1],
                left[2] * right[0] - left[0] * right[2],
                left[0] * right[1] - left[1] * right[0]);
        }

        constexpr T LengthSquared() const noexcept
        {
            return Dot(*this, *this);
        }

        T Length() const noexcept
        {
            if constexpr (N == 3 || N == 4)
            {
                const T squared = LengthSquared();
                if (squared >= std::numeric_limits<T>::min() && squared <= std::numeric_limits<T>::max())
                {
                    return std::sqrt(squared);
                }
            }

            // hypot avoids overflow/underflow while accumulating the norm.
            T length = 0;
            for (T value : Values)
            {
                length = std::hypot(length, value);
            }

            return length;
        }

        LIBE_NUMERICS_INLINE Vector Normalized() const
        {
#if LIBE_NUMERICS_SSE2
            if constexpr (std::same_as<T, float> && (N == 3 || N == 4))
            {
                Vector result;
                if (detail::Normalize<N>(Values.data(), result.Values.data()))
                {
                    return result;
                }
            }
#endif
            const T length = Length();
            if (!(length > T(0)) || !std::isfinite(length))
            {
                throw std::domain_error("Cannot normalize a zero or non-finite vector.");
            }

            return *this / length;
        }

        bool NearlyEquals(const Vector& other, T epsilon = T(1e-5)) const noexcept
        {
            for (std::size_t index = 0; index < N; ++index)
            {
                if (!(std::abs(Values[index] - other[index]) <= epsilon))
                {
                    return false;
                }
            }

            return true;
        }

        static constexpr Vector Zero() noexcept
        {
            return Vector();
        }
    };

    template<std::floating_point T = float>
    using Vector2 = Vector<T, 2>;

    template<std::floating_point T = float>
    using Vector3 = Vector<T, 3>;

    template<std::floating_point T = float>
    using Vector4 = Vector<T, 4>;

    using Vector2f = Vector2<float>;
    using Vector3f = Vector3<float>;
    using Vector4f = Vector4<float>;
}
