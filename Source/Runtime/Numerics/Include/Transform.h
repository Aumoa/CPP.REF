#pragma once

#include <Matrix.h>

namespace libe
{
    // A value type, independent of Object. Applies scale, rotation, then translation.
    template<std::floating_point T = float>
    struct Transform
    {
        Vector3<T> Position;
        Quaternion<T> Rotation;
        Vector3<T> Scale = Vector3<T>(T(1));

        static constexpr Transform Identity() noexcept
        {
            return Transform();
        }

        Matrix4x4<T> GetMatrix() const
        {
            return Matrix4x4<T>::AffineTransformation(Position, Scale, Rotation);
        }

        Vector3<T> TransformPoint(const Vector3<T>& point) const
        {
            return TransformVector(point) + Position;
        }

        // Includes scale; a direction without scale can use Rotation.RotateVector().
        Vector3<T> TransformVector(const Vector3<T>& vector) const
        {
            return Rotation.RotateVector(vector * Scale);
        }

        Vector3<T> InverseTransformPoint(const Vector3<T>& point) const
        {
            return InverseTransformVector(point - Position);
        }

        Vector3<T> InverseTransformVector(const Vector3<T>& vector) const
        {
            for (T scale : Scale.Values)
            {
                if (scale == T(0) || !std::isfinite(scale))
                {
                    throw std::domain_error("Cannot invert a zero or non-finite transform scale.");
                }
            }

            auto result = Rotation.Normalized().Conjugate().RotateVector(vector);
            for (std::size_t index = 0; index < 3; ++index)
            {
                result[index] /= Scale[index];
            }

            return result;
        }
    };

    using TransformF = Transform<float>;
}
