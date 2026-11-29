#pragma once

#include "Quaternion.h"
#include <algorithm>
#include <numbers>
#include <utility>

namespace libe
{
    // Row-major storage and row-vector multiplication: v * (a * b) applies a, then b.
    template<std::floating_point T, std::size_t RowCount, std::size_t ColumnCount>
        requires (RowCount > 0 && ColumnCount > 0)
    struct Matrix
    {
        std::array<Vector<T, ColumnCount>, RowCount> Rows = std::array<Vector<T, ColumnCount>, RowCount>();

        constexpr Matrix() noexcept = default;

        explicit constexpr Matrix(const std::array<Vector<T, ColumnCount>, RowCount>& rows) noexcept
            : Rows(rows)
        {
        }

        template<class... Elements>
            requires (sizeof...(Elements) == RowCount * ColumnCount && (std::convertible_to<Elements, T> && ...))
        explicit constexpr Matrix(Elements... elements) noexcept
        {
            const std::array<T, RowCount * ColumnCount> values
            {
                static_cast<T>(elements)...
            };
            for (std::size_t row = 0; row < RowCount; ++row)
            {
                for (std::size_t column = 0; column < ColumnCount; ++column)
                {
                    Rows[row][column] = values[row * ColumnCount + column];
                }
            }
        }

        constexpr auto& operator[](std::size_t row) noexcept
        {
            return Rows[row];
        }

        constexpr const auto& operator[](std::size_t row) const noexcept
        {
            return Rows[row];
        }

        constexpr bool operator==(const Matrix&) const noexcept = default;

        static constexpr Matrix Identity() noexcept
        {
            Matrix result;
            for (std::size_t index = 0; index < std::min(RowCount, ColumnCount); ++index)
            {
                result[index][index] = T(1);
            }

            return result;
        }

        LIBE_NUMERICS_INLINE constexpr Matrix<T, ColumnCount, RowCount> Transposed() const noexcept
        {
#if LIBE_NUMERICS_SSE2
            if constexpr (std::same_as<T, float> && RowCount == ColumnCount && (RowCount == 3 || RowCount == 4))
            {
                if !consteval
                {
                    return Matrix(detail::TransposedRows<RowCount>(Rows));
                }
            }
#endif
            Matrix<T, ColumnCount, RowCount> result;
            for (std::size_t row = 0; row < RowCount; ++row)
            {
                for (std::size_t column = 0; column < ColumnCount; ++column)
                {
                    result[column][row] = Rows[row][column];
                }
            }

            return result;
        }

        template<std::size_t OtherColumns>
        constexpr Matrix<T, RowCount, OtherColumns> operator*(const Matrix<T, ColumnCount, OtherColumns>& right) const noexcept
        {
#if LIBE_NUMERICS_SSE2
            if constexpr (std::same_as<T, float> && RowCount == ColumnCount && ColumnCount == OtherColumns &&
                (RowCount == 3 || RowCount == 4))
            {
                if !consteval
                {
                    Matrix<T, RowCount, OtherColumns> result;
                    detail::Multiply<RowCount>(Rows, right.Rows, result.Rows);
                    return result;
                }
                else
                {
                    return MultiplyScalar(right);
                }
            }
            else
#endif
            {
                return MultiplyScalar(right);
            }
        }

        constexpr Vector<T, ColumnCount> TransformVector(const Vector<T, RowCount>& vector) const noexcept
        {
#if LIBE_NUMERICS_SSE2
            if constexpr (std::same_as<T, float> && RowCount == ColumnCount && (RowCount == 3 || RowCount == 4))
            {
                if !consteval
                {
                    Vector<T, ColumnCount> result;
                    detail::Transform<RowCount>(Rows, vector.Values.data(), result.Values.data());
                    return result;
                }
                else
                {
                    return TransformVectorScalar(vector);
                }
            }
            else
#endif
            {
                return TransformVectorScalar(vector);
            }
        }

        bool NearlyEquals(const Matrix& other, T epsilon = T(1e-5)) const noexcept
        {
            for (std::size_t row = 0; row < RowCount; ++row)
            {
                if (!Rows[row].NearlyEquals(other[row], epsilon))
                {
                    return false;
                }
            }

            return true;
        }

        LIBE_NUMERICS_INLINE Matrix Inverse() const requires (RowCount == ColumnCount)
        {
#if LIBE_NUMERICS_SSE2
            if constexpr (std::same_as<T, float> && (RowCount == 3 || RowCount == 4))
            {
                bool accepted;
                const auto rows = detail::InverseRows<RowCount>(Rows, accepted);
                if (accepted)
                {
                    return Matrix(rows);
                }
            }
#endif
            return InversePivoted();
        }

        LIBE_NUMERICS_INLINE T Determinant() const requires (RowCount == ColumnCount)
        {
#if LIBE_NUMERICS_SSE2
            if constexpr (std::same_as<T, float> && (RowCount == 3 || RowCount == 4))
            {
                const T result = detail::Determinant<RowCount>(Rows);
                if (!std::isfinite(result))
                {
                    ValidateFinite();
                }

                return result;
            }
            else
#endif
            {
                return DeterminantPivoted();
            }
        }

        static Matrix AffineTransformation(const Vector3<T>& position, const Vector3<T>& scale,
            const Quaternion<T>& rotation) requires (RowCount == 4 && ColumnCount == 4)
        {
            const auto unit = rotation.Normalized();
            const T x = unit.Imaginary[0];
            const T y = unit.Imaginary[1];
            const T z = unit.Imaginary[2];
            const T w = unit.W;
            const T xx = T(2) * x * x;
            const T yy = T(2) * y * y;
            const T zz = T(2) * z * z;
            const T xy = T(2) * x * y;
            const T xz = T(2) * x * z;
            const T yz = T(2) * y * z;
            const T wx = T(2) * w * x;
            const T wy = T(2) * w * y;
            const T wz = T(2) * w * z;
            Matrix result(
                (T(1) - yy - zz) * scale[0], (xy + wz) * scale[0], (xz - wy) * scale[0], T(0),
                (xy - wz) * scale[1], (T(1) - xx - zz) * scale[1], (yz + wx) * scale[1], T(0),
                (xz + wy) * scale[2], (yz - wx) * scale[2], (T(1) - xx - yy) * scale[2], T(0),
                position[0], position[1], position[2], T(1));

            return result;
        }

        // Right-handed camera pose: +X right, +Y up, -Z forward. No scale.
        static Matrix ViewFromPose(const Vector3<T>& position, const Quaternion<T>& rotation)
            requires (RowCount == 4 && ColumnCount == 4)
        {
            const auto basis = AffineTransformation(Vector3<T>(), Vector3<T>(T(1)), rotation);
            const Matrix result(
                basis[0][0], basis[1][0], basis[2][0], T(0),
                basis[0][1], basis[1][1], basis[2][1], T(0),
                basis[0][2], basis[1][2], basis[2][2], T(0),
                -Vector3<T>::Dot(position, Vector3<T>(basis[0][0], basis[0][1], basis[0][2])),
                -Vector3<T>::Dot(position, Vector3<T>(basis[1][0], basis[1][1], basis[1][2])),
                -Vector3<T>::Dot(position, Vector3<T>(basis[2][0], basis[2][1], basis[2][2])), T(1));
            result.ValidateFinite();
            return result;
        }

        // Finite forward depth: near -> 0, far -> 1; vertical field of view in radians.
        static Matrix PerspectiveRightHanded(T verticalFovRadians, T aspectRatio, T nearPlane, T farPlane)
            requires (RowCount == 4 && ColumnCount == 4)
        {
            if (!std::isfinite(verticalFovRadians) || !(verticalFovRadians > T(0)) ||
                !(verticalFovRadians < std::numbers::pi_v<T>) ||
                !std::isfinite(aspectRatio) || !(aspectRatio > T(0)) ||
                !std::isfinite(nearPlane) || !(nearPlane > T(0)) ||
                !std::isfinite(farPlane) || !(farPlane > nearPlane))
            {
                throw std::domain_error("Invalid perspective projection parameters.");
            }

            const T verticalScale = T(1) / std::tan(verticalFovRadians / T(2));
            const T horizontalScale = verticalScale / aspectRatio;
            const T depthScale = farPlane / (nearPlane - farPlane);
            const Matrix result(
                horizontalScale, T(0), T(0), T(0),
                T(0), verticalScale, T(0), T(0),
                T(0), T(0), depthScale, T(-1),
                T(0), T(0), nearPlane * depthScale, T(0));
            result.ValidateFinite();
            if (!(horizontalScale > T(0)) || !(verticalScale > T(0)))
            {
                throw std::domain_error("Perspective projection exceeds the scalar range.");
            }

            return result;
        }

        static Matrix OrthographicRightHanded(T width, T height, T nearPlane, T farPlane)
            requires (RowCount == 4 && ColumnCount == 4)
        {
            if (!std::isfinite(width) || !(width > T(0)) ||
                !std::isfinite(height) || !(height > T(0)) ||
                !std::isfinite(nearPlane) || !(nearPlane >= T(0)) ||
                !std::isfinite(farPlane) || !(farPlane > nearPlane))
            {
                throw std::domain_error("Invalid orthographic projection parameters.");
            }

            const T horizontalScale = T(2) / width;
            const T verticalScale = T(2) / height;
            const T depthScale = T(1) / (nearPlane - farPlane);
            const Matrix result(
                horizontalScale, T(0), T(0), T(0),
                T(0), verticalScale, T(0), T(0),
                T(0), T(0), depthScale, T(0),
                T(0), T(0), nearPlane * depthScale, T(1));
            result.ValidateFinite();
            return result;
        }

        // Affine point transform (w = 1). No perspective divide.
        Vector3<T> TransformPoint(const Vector3<T>& point) const noexcept requires (RowCount == 4 && ColumnCount == 4)
        {
            const auto result = TransformVector(Vector4<T>(point[0], point[1], point[2], T(1)));
            return Vector3<T>(result[0], result[1], result[2]);
        }

        Vector3<T> TransformDirection(const Vector3<T>& direction) const noexcept requires (RowCount == 4 && ColumnCount == 4)
        {
            const auto result = TransformVector(Vector4<T>(direction[0], direction[1], direction[2], T(0)));
            return Vector3<T>(result[0], result[1], result[2]);
        }

    private:
        constexpr Vector<T, ColumnCount> TransformVectorScalar(const Vector<T, RowCount>& vector) const noexcept
        {
            Vector<T, ColumnCount> result;
            for (std::size_t column = 0; column < ColumnCount; ++column)
            {
                for (std::size_t row = 0; row < RowCount; ++row)
                {
                    result[column] += vector[row] * Rows[row][column];
                }
            }

            return result;
        }

        template<std::size_t OtherColumns>
        constexpr Matrix<T, RowCount, OtherColumns> MultiplyScalar(const Matrix<T, ColumnCount, OtherColumns>& right) const noexcept
        {
            Matrix<T, RowCount, OtherColumns> result;
            for (std::size_t row = 0; row < RowCount; ++row)
            {
                for (std::size_t column = 0; column < OtherColumns; ++column)
                {
                    for (std::size_t inner = 0; inner < ColumnCount; ++inner)
                    {
                        result[row][column] += Rows[row][inner] * right[inner][column];
                    }
                }
            }

            return result;
        }

        Matrix InversePivoted() const requires (RowCount == ColumnCount)
        {
            ValidateFinite();
            Matrix work = *this;
            Matrix result = Identity();
            for (std::size_t column = 0; column < ColumnCount; ++column)
            {
                const auto pivot = work.FindPivot(column);
                if (work[pivot][column] == T(0))
                {
                    throw std::domain_error("Cannot invert a singular matrix.");
                }

                std::swap(work[column], work[pivot]);
                std::swap(result[column], result[pivot]);
                const T divisor = work[column][column];
                work[column] /= divisor;
                result[column] /= divisor;
                for (std::size_t row = 0; row < RowCount; ++row)
                {
                    if (row != column)
                    {
                        const T factor = work[row][column];
                        work[row] -= work[column] * factor;
                        result[row] -= result[column] * factor;
                    }
                }
            }

            result.ValidateFinite();
            return result;
        }

        T DeterminantPivoted() const requires (RowCount == ColumnCount)
        {
            ValidateFinite();
            Matrix work = *this;
            T result = 1;
            for (std::size_t column = 0; column < ColumnCount; ++column)
            {
                const auto pivot = work.FindPivot(column);
                if (work[pivot][column] == T(0))
                {
                    return T(0);
                }

                if (pivot != column)
                {
                    std::swap(work[column], work[pivot]);
                    result = -result;
                }

                const T divisor = work[column][column];
                result *= divisor;
                for (std::size_t row = column + 1; row < RowCount; ++row)
                {
                    const T factor = work[row][column] / divisor;
                    work[row] -= work[column] * factor;
                }
            }

            return result;
        }

        void ValidateFinite() const
        {
            for (const auto& row : Rows)
            {
                for (T value : row.Values)
                {
                    if (!std::isfinite(value))
                    {
                        throw std::domain_error("Matrix operation produced or received a non-finite value.");
                    }
                }
            }
        }

        std::size_t FindPivot(std::size_t column) const
        {
            auto pivot = column;
            for (std::size_t row = column + 1; row < RowCount; ++row)
            {
                if (std::abs(Rows[row][column]) > std::abs(Rows[pivot][column]))
                {
                    pivot = row;
                }
            }

            return pivot;
        }
    };

    template<std::floating_point T = float>
    using Matrix2x2 = Matrix<T, 2, 2>;

    template<std::floating_point T = float>
    using Matrix3x2 = Matrix<T, 3, 2>;

    template<std::floating_point T = float>
    using Matrix3x3 = Matrix<T, 3, 3>;

    template<std::floating_point T = float>
    using Matrix4x4 = Matrix<T, 4, 4>;

    using Matrix2x2f = Matrix2x2<float>;
    using Matrix3x2f = Matrix3x2<float>;
    using Matrix3x3f = Matrix3x3<float>;
    using Matrix4x4f = Matrix4x4<float>;
}
