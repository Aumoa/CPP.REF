#pragma once

#include "Color.h"
#include "Transform.h"
#include <array>
#include <cstddef>

namespace libe::bindings
{
    // Packed logical components, independent of native SIMD representation/alignment.
    template<std::size_t Count>
    struct NumericValue
    {
        std::array<float, Count> Values;
    };

    inline NumericValue<4> ColorfToBoundary(const Colorf& value) noexcept
    {
        return NumericValue<4>
        {
            .Values = value.ToArray(),
        };
    }

    inline Colorf ColorfFromBoundary(const NumericValue<4>& value) noexcept
    {
        return Colorf(value.Values[0], value.Values[1], value.Values[2], value.Values[3]);
    }

    inline NumericValue<2> Vector2fToBoundary(const Vector2f& value) noexcept
    {
        return NumericValue<2>
        {
            .Values =
            {
                value[0],
                value[1],
            },
        };
    }

    inline Vector2f Vector2fFromBoundary(const NumericValue<2>& value) noexcept
    {
        return Vector2f(
            value.Values[0],
            value.Values[1]);
    }

    inline NumericValue<3> Vector3fToBoundary(const Vector3f& value) noexcept
    {
        return NumericValue<3>
        {
            .Values =
            {
                value[0],
                value[1],
                value[2],
            },
        };
    }

    inline Vector3f Vector3fFromBoundary(const NumericValue<3>& value) noexcept
    {
        return Vector3f(
            value.Values[0],
            value.Values[1],
            value.Values[2]);
    }

    inline NumericValue<4> Vector4fToBoundary(const Vector4f& value) noexcept
    {
        return NumericValue<4>
        {
            .Values =
            {
                value[0],
                value[1],
                value[2],
                value[3],
            },
        };
    }

    inline Vector4f Vector4fFromBoundary(const NumericValue<4>& value) noexcept
    {
        return Vector4f(
            value.Values[0],
            value.Values[1],
            value.Values[2],
            value.Values[3]);
    }

    inline NumericValue<4> QuaternionfToBoundary(const Quaternionf& value) noexcept
    {
        return NumericValue<4>
        {
            .Values =
            {
                value.Imaginary[0],
                value.Imaginary[1],
                value.Imaginary[2],
                value.W,
            },
        };
    }

    inline Quaternionf QuaternionfFromBoundary(const NumericValue<4>& value) noexcept
    {
        return Quaternionf(
            value.Values[0],
            value.Values[1],
            value.Values[2],
            value.Values[3]);
    }

    inline NumericValue<4> Matrix2x2fToBoundary(const Matrix2x2f& value) noexcept
    {
        return NumericValue<4>
        {
            .Values =
            {
                value[0][0],
                value[0][1],
                value[1][0],
                value[1][1],
            },
        };
    }

    inline Matrix2x2f Matrix2x2fFromBoundary(const NumericValue<4>& value) noexcept
    {
        return Matrix2x2f(
            value.Values[0],
            value.Values[1],
            value.Values[2],
            value.Values[3]);
    }

    inline NumericValue<6> Matrix3x2fToBoundary(const Matrix3x2f& value) noexcept
    {
        return NumericValue<6>
        {
            .Values =
            {
                value[0][0],
                value[0][1],
                value[1][0],
                value[1][1],
                value[2][0],
                value[2][1],
            },
        };
    }

    inline Matrix3x2f Matrix3x2fFromBoundary(const NumericValue<6>& value) noexcept
    {
        return Matrix3x2f(
            value.Values[0],
            value.Values[1],
            value.Values[2],
            value.Values[3],
            value.Values[4],
            value.Values[5]);
    }

    inline NumericValue<9> Matrix3x3fToBoundary(const Matrix3x3f& value) noexcept
    {
        return NumericValue<9>
        {
            .Values =
            {
                value[0][0],
                value[0][1],
                value[0][2],
                value[1][0],
                value[1][1],
                value[1][2],
                value[2][0],
                value[2][1],
                value[2][2],
            },
        };
    }

    inline Matrix3x3f Matrix3x3fFromBoundary(const NumericValue<9>& value) noexcept
    {
        return Matrix3x3f(
            value.Values[0],
            value.Values[1],
            value.Values[2],
            value.Values[3],
            value.Values[4],
            value.Values[5],
            value.Values[6],
            value.Values[7],
            value.Values[8]);
    }

    inline NumericValue<16> Matrix4x4fToBoundary(const Matrix4x4f& value) noexcept
    {
        return NumericValue<16>
        {
            .Values =
            {
                value[0][0],
                value[0][1],
                value[0][2],
                value[0][3],
                value[1][0],
                value[1][1],
                value[1][2],
                value[1][3],
                value[2][0],
                value[2][1],
                value[2][2],
                value[2][3],
                value[3][0],
                value[3][1],
                value[3][2],
                value[3][3],
            },
        };
    }

    inline Matrix4x4f Matrix4x4fFromBoundary(const NumericValue<16>& value) noexcept
    {
        return Matrix4x4f(
            value.Values[0],
            value.Values[1],
            value.Values[2],
            value.Values[3],
            value.Values[4],
            value.Values[5],
            value.Values[6],
            value.Values[7],
            value.Values[8],
            value.Values[9],
            value.Values[10],
            value.Values[11],
            value.Values[12],
            value.Values[13],
            value.Values[14],
            value.Values[15]);
    }

    inline NumericValue<10> TransformfToBoundary(const Transformf& value) noexcept
    {
        return NumericValue<10>
        {
            .Values =
            {
                value.Position[0],
                value.Position[1],
                value.Position[2],
                value.Rotation.Imaginary[0],
                value.Rotation.Imaginary[1],
                value.Rotation.Imaginary[2],
                value.Rotation.W,
                value.Scale[0],
                value.Scale[1],
                value.Scale[2],
            },
        };
    }

    inline Transformf TransformfFromBoundary(const NumericValue<10>& value) noexcept
    {
        return Transformf
        {
            .Position = Vector3f(value.Values[0], value.Values[1], value.Values[2]),
            .Rotation = Quaternionf(value.Values[3], value.Values[4], value.Values[5], value.Values[6]),
            .Scale = Vector3f(value.Values[7], value.Values[8], value.Values[9]),
        };
    }
}
