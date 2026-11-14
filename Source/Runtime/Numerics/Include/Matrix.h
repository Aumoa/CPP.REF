#pragma once

#include <Quaternion.h>
#include <algorithm>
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

        constexpr Matrix<T, ColumnCount, RowCount> Transposed() const noexcept
        {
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

        constexpr Vector<T, ColumnCount> TransformVector(const Vector<T, RowCount>& vector) const noexcept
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

        Matrix Inverse() const requires (RowCount == ColumnCount)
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

        T Determinant() const requires (RowCount == ColumnCount)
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

        static Matrix AffineTransformation(const Vector3<T>& position, const Vector3<T>& scale,
            const Quaternion<T>& rotation) requires (RowCount == 4 && ColumnCount == 4)
        {
            const auto unit = rotation.Normalized();
            Matrix result = Identity();
            for (std::size_t row = 0; row < 3; ++row)
            {
                Vector3<T> axis;
                axis[row] = scale[row];
                const auto rotated = unit.RotateVector(axis);
                for (std::size_t column = 0; column < 3; ++column)
                {
                    result[row][column] = rotated[column];
                }

                result[3][row] = position[row];
            }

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

    using Matrix2x2F = Matrix2x2<float>;
    using Matrix3x2F = Matrix3x2<float>;
    using Matrix3x3F = Matrix3x3<float>;
    using Matrix4x4F = Matrix4x4<float>;
}
