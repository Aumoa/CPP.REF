#pragma once

#include "Vector.h"

namespace libe
{
    template<std::floating_point T = float>
    struct Quaternion
    {
        Vector3<T> Vector_;
        T W = T(1);

        constexpr Quaternion() noexcept = default;

        constexpr Quaternion(T x, T y, T z, T w) noexcept
            : Vector_(x, y, z)
            , W(w)
        {
        }

        constexpr Quaternion(const Vector3<T>& vector, T w) noexcept
            : Vector_(vector)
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
            return Quaternion(-Vector_, W);
        }

        Quaternion Normalized() const
        {
            const auto components = Vector4<T>(Vector_[0], Vector_[1], Vector_[2], W).Normalized();
            return Quaternion(components[0], components[1], components[2], components[3]);
        }

        Quaternion Inverse() const
        {
            const T length = Vector4<T>(Vector_[0], Vector_[1], Vector_[2], W).Length();
            if (!(length > T(0)) || !std::isfinite(length))
            {
                throw std::domain_error("Cannot invert a zero or non-finite quaternion.");
            }

            return Quaternion((-Vector_ / length) / length, (W / length) / length);
        }

        // Hamilton product: (left * right) applies right, then left.
        constexpr Quaternion operator*(const Quaternion& right) const noexcept
        {
            return Quaternion(
                right.Vector_ * W + Vector_ * right.W + Vector3<T>::Cross(Vector_, right.Vector_),
                W * right.W - Vector3<T>::Dot(Vector_, right.Vector_));
        }

        Vector3<T> RotateVector(const Vector3<T>& vector) const
        {
            const Quaternion rotation = Normalized();
            const auto twiceCross = T(2) * Vector3<T>::Cross(rotation.Vector_, vector);
            return vector + rotation.W * twiceCross + Vector3<T>::Cross(rotation.Vector_, twiceCross);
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

    using Quaternionf = Quaternion<float>;
}
