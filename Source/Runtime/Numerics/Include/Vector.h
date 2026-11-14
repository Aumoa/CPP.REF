#pragma once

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
        std::array<T, N> m_values = std::array<T, N>();

        constexpr Vector() noexcept = default;

        explicit constexpr Vector(T scalar) noexcept
        {
            m_values.fill(scalar);
        }

        template<class... Elements>
            requires (sizeof...(Elements) == N && N > 1 && (std::convertible_to<Elements, T> && ...))
        constexpr Vector(Elements... elements) noexcept
            : m_values
            {
                static_cast<T>(elements)...
            }
        {
        }

        constexpr T& operator[](std::size_t index) noexcept
        {
            return m_values[index];
        }

        constexpr const T& operator[](std::size_t index) const noexcept
        {
            return m_values[index];
        }

        constexpr bool operator==(const Vector&) const noexcept = default;

        constexpr Vector operator-() const noexcept
        {
            return *this * T(-1);
        }

        constexpr Vector& operator+=(const Vector& other) noexcept
        {
            for (std::size_t index = 0; index < N; ++index)
            {
                m_values[index] += other[index];
            }

            return *this;
        }

        constexpr Vector& operator-=(const Vector& other) noexcept
        {
            for (std::size_t index = 0; index < N; ++index)
            {
                m_values[index] -= other[index];
            }

            return *this;
        }

        constexpr Vector& operator*=(T scalar) noexcept
        {
            for (T& value : m_values)
            {
                value *= scalar;
            }

            return *this;
        }

        constexpr Vector& operator/=(T scalar)
        {
            if (scalar == T(0))
            {
                throw std::domain_error("Cannot divide a vector by zero.");
            }

            for (T& value : m_values)
            {
                value /= scalar;
            }

            return *this;
        }

        friend constexpr Vector operator+(Vector left, const Vector& right) noexcept
        {
            return left += right;
        }

        friend constexpr Vector operator-(Vector left, const Vector& right) noexcept
        {
            return left -= right;
        }

        friend constexpr Vector operator*(Vector vector, T scalar) noexcept
        {
            return vector *= scalar;
        }

        friend constexpr Vector operator*(T scalar, Vector vector) noexcept
        {
            return vector *= scalar;
        }

        // Component-wise multiplication, used for non-uniform scale.
        friend constexpr Vector operator*(Vector left, const Vector& right) noexcept
        {
            for (std::size_t index = 0; index < N; ++index)
            {
                left[index] *= right[index];
            }

            return left;
        }

        friend constexpr Vector operator/(Vector vector, T scalar)
        {
            return vector /= scalar;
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
            // hypot avoids overflow/underflow while accumulating the norm.
            T length = 0;
            for (T value : m_values)
            {
                length = std::hypot(length, value);
            }

            return length;
        }

        Vector Normalized() const
        {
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
                if (!(std::abs(m_values[index] - other[index]) <= epsilon))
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

    using Vector2F = Vector2<float>;
    using Vector3F = Vector3<float>;
    using Vector4F = Vector4<float>;
}
