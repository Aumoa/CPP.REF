#pragma once

#include <Quaternion.h>

namespace libe
{
    // A value type, independent of Object. Applies scale, rotation, then translation.
    template<std::floating_point T = float>
    struct Transform
    {
        Vector3<T> m_position;
        Quaternion<T> m_rotation;
        Vector3<T> m_scale = Vector3<T>(T(1));

        static constexpr Transform Identity() noexcept
        {
            return Transform();
        }

        Vector3<T> TransformPoint(const Vector3<T>& point) const
        {
            return TransformVector(point) + m_position;
        }

        // Includes scale; a direction without scale can use m_rotation.RotateVector().
        Vector3<T> TransformVector(const Vector3<T>& vector) const
        {
            return m_rotation.RotateVector(vector * m_scale);
        }

        Vector3<T> InverseTransformPoint(const Vector3<T>& point) const
        {
            return InverseTransformVector(point - m_position);
        }

        Vector3<T> InverseTransformVector(const Vector3<T>& vector) const
        {
            for (T scale : m_scale.m_values)
            {
                if (scale == T(0) || !std::isfinite(scale))
                {
                    throw std::domain_error("Cannot invert a zero or non-finite transform scale.");
                }
            }

            auto result = m_rotation.Normalized().Conjugate().RotateVector(vector);
            for (std::size_t index = 0; index < 3; ++index)
            {
                result[index] /= m_scale[index];
            }

            return result;
        }
    };

    using TransformF = Transform<float>;
}
