#pragma once

#include "Vector.h"

namespace libe
{
    template<std::floating_point T = float>
    struct Quaternion
    {
        Vector3<T> Imaginary;
        T W = T(1);

        constexpr Quaternion() noexcept = default;

        constexpr Quaternion(T x, T y, T z, T w) noexcept
            : Imaginary(x, y, z)
            , W(w)
        {
        }

        constexpr Quaternion(const Vector3<T>& vector, T w) noexcept
            : Imaginary(vector)
            , W(w)
        {
        }

        constexpr bool operator==(const Quaternion&) const noexcept = default;

        static constexpr Quaternion Identity() noexcept
        {
            return Quaternion();
        }

        constexpr Quaternion Conjugate() const noexcept
        {
            return Quaternion(-Imaginary, W);
        }

        Quaternion Normalized() const
        {
            const auto components = Vector4<T>(Imaginary[0], Imaginary[1], Imaginary[2], W).Normalized();
            return Quaternion(components[0], components[1], components[2], components[3]);
        }

        Quaternion Inverse() const
        {
            const T length = Vector4<T>(Imaginary[0], Imaginary[1], Imaginary[2], W).Length();
            if (!(length > T(0)) || !std::isfinite(length))
            {
                throw std::domain_error("Cannot invert a zero or non-finite quaternion.");
            }

            return Quaternion((-Imaginary / length) / length, (W / length) / length);
        }

        // Hamilton product: (left * right) applies right, then left.
        constexpr Quaternion operator*(const Quaternion& right) const noexcept
        {
            return Quaternion(
                right.Imaginary * W + Imaginary * right.W + Vector3<T>::Cross(Imaginary, right.Imaginary),
                W * right.W - Vector3<T>::Dot(Imaginary, right.Imaginary));
        }

        Vector3<T> RotateVector(const Vector3<T>& vector) const
        {
            const Quaternion rotation = Normalized();
            const auto twiceCross = T(2) * Vector3<T>::Cross(rotation.Imaginary, vector);
            return vector + rotation.W * twiceCross + Vector3<T>::Cross(rotation.Imaginary, twiceCross);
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
