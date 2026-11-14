#pragma once

#include <Vector.h>

namespace libe
{
    template<std::floating_point T = float>
    struct Quaternion
    {
        Vector3<T> m_vector;
        T m_w = T(1);

        constexpr Quaternion() noexcept = default;

        constexpr Quaternion(T x, T y, T z, T w) noexcept
            : m_vector(x, y, z)
            , m_w(w)
        {
        }

        constexpr Quaternion(const Vector3<T>& vector, T w) noexcept
            : m_vector(vector)
            , m_w(w)
        {
        }

        constexpr bool operator==(const Quaternion&) const noexcept = default;

        static constexpr Quaternion Identity() noexcept
        {
            return Quaternion();
        }

        constexpr Quaternion Conjugate() const noexcept
        {
            return Quaternion(-m_vector, m_w);
        }

        Quaternion Normalized() const
        {
            const auto components = Vector4<T>(m_vector[0], m_vector[1], m_vector[2], m_w).Normalized();
            return Quaternion(components[0], components[1], components[2], components[3]);
        }

        Quaternion Inverse() const
        {
            const T length = Vector4<T>(m_vector[0], m_vector[1], m_vector[2], m_w).Length();
            if (!(length > T(0)) || !std::isfinite(length))
            {
                throw std::domain_error("Cannot invert a zero or non-finite quaternion.");
            }

            return Quaternion((-m_vector / length) / length, (m_w / length) / length);
        }

        // Hamilton product: (left * right) applies right, then left.
        constexpr Quaternion operator*(const Quaternion& right) const noexcept
        {
            return Quaternion(
                right.m_vector * m_w + m_vector * right.m_w + Vector3<T>::Cross(m_vector, right.m_vector),
                m_w * right.m_w - Vector3<T>::Dot(m_vector, right.m_vector));
        }

        Vector3<T> RotateVector(const Vector3<T>& vector) const
        {
            const Quaternion rotation = Normalized();
            const auto twiceCross = T(2) * Vector3<T>::Cross(rotation.m_vector, vector);
            return vector + rotation.m_w * twiceCross + Vector3<T>::Cross(rotation.m_vector, twiceCross);
        }

        static Quaternion FromAxisAngle(const Vector3<T>& axis, T angleRadians)
        {
            if (!std::isfinite(angleRadians))
            {
                throw std::domain_error("Rotation angle must be finite.");
            }

            const auto normal = axis.Normalized();
            const T halfAngle = angleRadians / T(2);
            return Quaternion(normal * std::sin(halfAngle), std::cos(halfAngle));
        }
    };

    using QuaternionF = Quaternion<float>;
}
