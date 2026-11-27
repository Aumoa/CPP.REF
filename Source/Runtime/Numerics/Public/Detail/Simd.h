#pragma once

#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <type_traits>
#include <utility>

#if defined(_MSC_VER)
#define LIBE_NUMERICS_INLINE __forceinline
#elif defined(__GNUC__) || defined(__clang__)
#define LIBE_NUMERICS_INLINE inline __attribute__((always_inline))
#else
#define LIBE_NUMERICS_INLINE inline
#endif

#ifndef LIBE_NUMERICS_FORCE_SCALAR
#define LIBE_NUMERICS_FORCE_SCALAR 0
#endif

#if !LIBE_NUMERICS_FORCE_SCALAR && (defined(_M_X64) || defined(__SSE2__))
#define LIBE_NUMERICS_SSE2 1
#include <emmintrin.h>

namespace libe::detail
{
    template<class Action, std::size_t... Index>
    LIBE_NUMERICS_INLINE constexpr void Each(Action&& action, std::index_sequence<Index...>)
    {
        (action(std::integral_constant<std::size_t, Index>()), ...);
    }

    template<std::size_t N, class Action>
    LIBE_NUMERICS_INLINE constexpr void Unroll(Action&& action)
    {
        Each(std::forward<Action>(action), std::make_index_sequence<N>());
    }

    template<std::size_t N>
    LIBE_NUMERICS_INLINE __m128 Load(const float* vector)
    {
        static_assert(N == 3 || N == 4);
        if constexpr (N == 4)
        {
            return _mm_loadu_ps(vector);
        }
        else
        {
            // Read exactly 12 bytes, including when this is the last object on a page.
            return _mm_set_ps(0, vector[2], vector[1], vector[0]);
        }
    }

    template<std::size_t N>
    LIBE_NUMERICS_INLINE void Store(float* result, __m128 value)
    {
        if constexpr (N == 4)
        {
            _mm_storeu_ps(result, value);
        }
        else
        {
            _mm_store_ss(&result[0], value);
            _mm_store_ss(&result[1], _mm_shuffle_ps(value, value, _MM_SHUFFLE(1, 1, 1, 1)));
            _mm_store_ss(&result[2], _mm_shuffle_ps(value, value, _MM_SHUFFLE(2, 2, 2, 2)));
        }
    }

    template<std::size_t Row, std::size_t N, class Rows>
    LIBE_NUMERICS_INLINE __m128 LoadRow(const Rows& matrix)
    {
        static_assert(sizeof(Rows) == sizeof(float) * N * N);
        if constexpr (N == 3 && Row < 2)
        {
            // The extra lane belongs to the next row of this same matrix object.
            // XYZ-only matrix operations never use that lane in the stored result.
            __m128 result;
            std::memcpy(&result, reinterpret_cast<const std::byte*>(&matrix) + Row * N * sizeof(float), sizeof(result));
            return result;
        }
        else
        {
            return Load<N>(matrix[Row].Values.data());
        }
    }

    template<std::size_t Row, std::size_t N, class Rows>
    LIBE_NUMERICS_INLINE void StoreRow(Rows& matrix, __m128 value)
    {
        static_assert(std::is_trivially_copyable_v<Rows>);
        static_assert(sizeof(Rows) == sizeof(float) * N * N);
        if constexpr (N == 3)
        {
            // Store in increasing row order. Later rows replace the overlapping lane.
            constexpr auto sizeBytes = Row < 2 ? sizeof(value) : N * sizeof(float);
            std::memcpy(reinterpret_cast<std::byte*>(&matrix) + Row * N * sizeof(float), &value, sizeBytes);
        }
        else
        {
            _mm_storeu_ps(matrix[Row].Values.data(), value);
        }
    }

    template<std::size_t N, class Rows>
    LIBE_NUMERICS_INLINE void Transform(const Rows& matrix, const float* vector, float* output)
    {
        auto sum = _mm_mul_ps(_mm_set1_ps(vector[0]), LoadRow<0, N>(matrix));
        Unroll<N - 1>([&](auto index)
        {
            constexpr auto row = decltype(index)::value + 1;
            sum = _mm_add_ps(sum, _mm_mul_ps(_mm_set1_ps(vector[row]), LoadRow<row, N>(matrix)));
        });
        Store<N>(output, sum);
    }

    template<std::size_t N, class Rows>
    LIBE_NUMERICS_INLINE void Multiply(const Rows& left, const Rows& right, Rows& result)
    {
        const auto row0 = LoadRow<0, N>(right);
        const auto row1 = LoadRow<1, N>(right);
        const auto row2 = LoadRow<2, N>(right);
        Unroll<N>([&](auto row)
        {
            auto sum = _mm_mul_ps(_mm_set1_ps(left[row][0]), row0);
            sum = _mm_add_ps(sum, _mm_mul_ps(_mm_set1_ps(left[row][1]), row1));
            sum = _mm_add_ps(sum, _mm_mul_ps(_mm_set1_ps(left[row][2]), row2));
            if constexpr (N == 4)
            {
                sum = _mm_add_ps(sum, _mm_mul_ps(_mm_set1_ps(left[row][3]), LoadRow<3, N>(right)));
            }

            StoreRow<decltype(row)::value, N>(result, sum);
        });
    }

    template<class Row>
    LIBE_NUMERICS_INLINE Row MakeRow(__m128 value)
    {
        const float x = _mm_cvtss_f32(value);
        const float y = _mm_cvtss_f32(_mm_shuffle_ps(value, value, _MM_SHUFFLE(1, 1, 1, 1)));
        const float z = _mm_cvtss_f32(_mm_shuffle_ps(value, value, _MM_SHUFFLE(2, 2, 2, 2)));
        if constexpr (sizeof(Row) == 3 * sizeof(float))
        {
            return Row(x, y, z);
        }
        else
        {
            const float w = _mm_cvtss_f32(_mm_shuffle_ps(value, value, _MM_SHUFFLE(3, 3, 3, 3)));
            return Row(x, y, z, w);
        }
    }

    template<std::size_t N, class Rows>
    LIBE_NUMERICS_INLINE Rows TransposedRows(const Rows& matrix)
    {
        auto row0 = Load<N>(matrix[0].Values.data());
        auto row1 = Load<N>(matrix[1].Values.data());
        auto row2 = Load<N>(matrix[2].Values.data());
        auto row3 = _mm_setzero_ps();
        if constexpr (N == 4)
        {
            row3 = Load<4>(matrix[3].Values.data());
        }

        _MM_TRANSPOSE4_PS(row0, row1, row2, row3);
        using Row = typename Rows::value_type;
        if constexpr (N == 3)
        {
            return Rows
            {
                MakeRow<Row>(row0), MakeRow<Row>(row1), MakeRow<Row>(row2)
            };
        }
        else
        {
            struct RegisterRows
            {
                __m128 Row0;
                __m128 Row1;
                __m128 Row2;
                __m128 Row3;
            };
            static_assert(sizeof(Rows) == sizeof(RegisterRows));
            return std::bit_cast<Rows>(RegisterRows
            {
                row0, row1, row2, row3
            });
        }
    }

    LIBE_NUMERICS_INLINE __m128 Cross3(__m128 left, __m128 right)
    {
        const auto lyzx = _mm_shuffle_ps(left, left, _MM_SHUFFLE(3, 0, 2, 1));
        const auto lzxy = _mm_shuffle_ps(left, left, _MM_SHUFFLE(3, 1, 0, 2));
        const auto ryzx = _mm_shuffle_ps(right, right, _MM_SHUFFLE(3, 0, 2, 1));
        const auto rzxy = _mm_shuffle_ps(right, right, _MM_SHUFFLE(3, 1, 0, 2));
        return _mm_sub_ps(_mm_mul_ps(lyzx, rzxy), _mm_mul_ps(lzxy, ryzx));
    }

    struct Minors4
    {
        __m128 First;
        __m128 Second;
        __m128 Third;
    };

    LIBE_NUMERICS_INLINE Minors4 MakeMinors4(__m128 c, __m128 d)
    {
        const auto c1 = _mm_shuffle_ps(c, c, _MM_SHUFFLE(0, 3, 2, 1));
        const auto c2 = _mm_shuffle_ps(c, c, _MM_SHUFFLE(1, 0, 3, 2));
        const auto c3 = _mm_shuffle_ps(c, c, _MM_SHUFFLE(2, 1, 0, 3));
        const auto d1 = _mm_shuffle_ps(d, d, _MM_SHUFFLE(0, 3, 2, 1));
        const auto d2 = _mm_shuffle_ps(d, d, _MM_SHUFFLE(1, 0, 3, 2));
        const auto d3 = _mm_shuffle_ps(d, d, _MM_SHUFFLE(2, 1, 0, 3));
        return Minors4
        {
            _mm_sub_ps(_mm_mul_ps(c2, d3), _mm_mul_ps(c3, d2)),
            _mm_sub_ps(_mm_mul_ps(c1, d3), _mm_mul_ps(c3, d1)),
            _mm_sub_ps(_mm_mul_ps(c1, d2), _mm_mul_ps(c2, d1))
        };
    }

    LIBE_NUMERICS_INLINE __m128 Cofactor4(__m128 b, const Minors4& minors)
    {
        const auto b1 = _mm_shuffle_ps(b, b, _MM_SHUFFLE(0, 3, 2, 1));
        const auto b2 = _mm_shuffle_ps(b, b, _MM_SHUFFLE(1, 0, 3, 2));
        const auto b3 = _mm_shuffle_ps(b, b, _MM_SHUFFLE(2, 1, 0, 3));
        const auto first = _mm_mul_ps(b1, minors.First);
        const auto second = _mm_mul_ps(b2, minors.Second);
        const auto third = _mm_mul_ps(b3, minors.Third);
        return _mm_xor_ps(_mm_add_ps(_mm_sub_ps(first, second), third), _mm_set_ps(-0.0f, 0.0f, -0.0f, 0.0f));
    }

    template<std::size_t N>
    LIBE_NUMERICS_INLINE float Sum(__m128 value)
    {
        auto sum = _mm_add_ss(value, _mm_shuffle_ps(value, value, _MM_SHUFFLE(1, 1, 1, 1)));
        sum = _mm_add_ss(sum, _mm_shuffle_ps(value, value, _MM_SHUFFLE(2, 2, 2, 2)));
        if constexpr (N == 4)
        {
            sum = _mm_add_ss(sum, _mm_shuffle_ps(value, value, _MM_SHUFFLE(3, 3, 3, 3)));
        }

        return _mm_cvtss_f32(sum);
    }

    template<std::size_t N, class Rows>
    LIBE_NUMERICS_INLINE float Determinant(const Rows& matrix)
    {
        const auto row0 = LoadRow<0, N>(matrix);
        const auto row1 = LoadRow<1, N>(matrix);
        const auto row2 = LoadRow<2, N>(matrix);
        if constexpr (N == 3)
        {
            return Sum<3>(_mm_mul_ps(row0, Cross3(row1, row2)));
        }
        else
        {
            return Sum<4>(_mm_mul_ps(row0, Cofactor4(row1, MakeMinors4(row2, LoadRow<3, N>(matrix)))));
        }
    }

    template<std::size_t N, class Rows>
    LIBE_NUMERICS_INLINE Rows InverseRows(const Rows& matrix, bool& accepted)
    {
        const auto row0 = LoadRow<0, N>(matrix);
        const auto row1 = LoadRow<1, N>(matrix);
        const auto row2 = LoadRow<2, N>(matrix);
        auto row3 = _mm_setzero_ps();
        auto cofactor0 = _mm_setzero_ps();
        auto cofactor1 = _mm_setzero_ps();
        auto cofactor2 = _mm_setzero_ps();
        auto cofactor3 = _mm_setzero_ps();
        if constexpr (N == 3)
        {
            cofactor0 = Cross3(row1, row2);
            cofactor1 = Cross3(row2, row0);
            cofactor2 = Cross3(row0, row1);
        }
        else
        {
            row3 = LoadRow<3, N>(matrix);
            const auto lower = MakeMinors4(row2, row3);
            const auto upper = MakeMinors4(row0, row1);
            const auto negative = _mm_set1_ps(-0.0f);
            cofactor0 = Cofactor4(row1, lower);
            cofactor1 = _mm_xor_ps(Cofactor4(row0, lower), negative);
            cofactor2 = Cofactor4(row3, upper);
            cofactor3 = _mm_xor_ps(Cofactor4(row2, upper), negative);
        }

        const auto products = _mm_mul_ps(row0, cofactor0);
        const float determinant = Sum<N>(products);
        const auto absoluteMask = _mm_castsi128_ps(_mm_set1_epi32(0x7fffffff));
        auto maxInput = _mm_max_ps(_mm_and_ps(row0, absoluteMask), _mm_and_ps(row1, absoluteMask));
        maxInput = _mm_max_ps(maxInput, _mm_and_ps(row2, absoluteMask));
        auto maxCofactor = _mm_max_ps(_mm_and_ps(cofactor0, absoluteMask), _mm_and_ps(cofactor1, absoluteMask));
        maxCofactor = _mm_max_ps(maxCofactor, _mm_and_ps(cofactor2, absoluteMask));
        if constexpr (N == 4)
        {
            maxInput = _mm_max_ps(maxInput, _mm_and_ps(row3, absoluteMask));
            maxCofactor = _mm_max_ps(maxCofactor, _mm_and_ps(cofactor3, absoluteMask));
        }
        else
        {
            const auto xyz = _mm_castsi128_ps(_mm_set_epi32(0, -1, -1, -1));
            maxInput = _mm_and_ps(maxInput, xyz);
            maxCofactor = _mm_and_ps(maxCofactor, xyz);
        }

        auto maximum = [](__m128 value)
        {
            value = _mm_max_ps(value, _mm_shuffle_ps(value, value, _MM_SHUFFLE(1, 0, 3, 2)));
            value = _mm_max_ps(value, _mm_shuffle_ps(value, value, _MM_SHUFFLE(2, 3, 0, 1)));
            return _mm_cvtss_f32(value);
        };
        // Conservative max-entry condition proxy; sensitive cases use pivoting.
        constexpr float kConditionLimit = 1024.0f;
        const float threshold = (maximum(maxInput) * maximum(maxCofactor)) / kConditionLimit;
        accepted = false;
        if (!(std::abs(determinant) > threshold) || !std::isfinite(determinant))
        {
            return Rows();
        }

        _MM_TRANSPOSE4_PS(cofactor0, cofactor1, cofactor2, cofactor3);
        const auto divisor = _mm_set1_ps(determinant);
        const auto result0 = _mm_div_ps(cofactor0, divisor);
        const auto result1 = _mm_div_ps(cofactor1, divisor);
        const auto result2 = _mm_div_ps(cofactor2, divisor);
        const auto result3 = _mm_div_ps(cofactor3, divisor);
        const auto limit = _mm_set1_ps(std::numeric_limits<float>::max());
        auto finite = _mm_cmple_ps(_mm_and_ps(result0, absoluteMask), limit);
        finite = _mm_and_ps(finite, _mm_cmple_ps(_mm_and_ps(result1, absoluteMask), limit));
        finite = _mm_and_ps(finite, _mm_cmple_ps(_mm_and_ps(result2, absoluteMask), limit));
        if constexpr (N == 4)
        {
            finite = _mm_and_ps(finite, _mm_cmple_ps(_mm_and_ps(result3, absoluteMask), limit));
        }

        constexpr int kMask = N == 4 ? 15 : 7;
        if ((_mm_movemask_ps(finite) & kMask) != kMask)
        {
            return Rows();
        }

        accepted = true;
        using Row = typename Rows::value_type;
        if constexpr (N == 3)
        {
            return Rows
            {
                MakeRow<Row>(result0), MakeRow<Row>(result1), MakeRow<Row>(result2)
            };
        }
        else
        {
            struct Registers
            {
                __m128 Row0;
                __m128 Row1;
                __m128 Row2;
                __m128 Row3;
            };
            return std::bit_cast<Rows>(Registers
            {
                result0, result1, result2, result3
            });
        }
    }

    template<std::size_t N>
    LIBE_NUMERICS_INLINE bool Normalize(const float* input, float* output)
    {
        const auto value = Load<N>(input);
        const auto products = _mm_mul_ps(value, value);
        auto squared = _mm_add_ss(products, _mm_shuffle_ps(products, products, _MM_SHUFFLE(1, 1, 1, 1)));
        squared = _mm_add_ss(squared, _mm_shuffle_ps(products, products, _MM_SHUFFLE(2, 2, 2, 2)));
        if constexpr (N == 4)
        {
            squared = _mm_add_ss(squared, _mm_shuffle_ps(products, products, _MM_SHUFFLE(3, 3, 3, 3)));
        }

        const float lengthSquared = _mm_cvtss_f32(squared);
        if (!(lengthSquared >= std::numeric_limits<float>::min() && lengthSquared <= std::numeric_limits<float>::max()))
        {
            return false;
        }

        const auto length = _mm_sqrt_ps(_mm_shuffle_ps(squared, squared, 0));
        Store<N>(output, _mm_div_ps(value, length));
        return true;
    }
}
#else
#define LIBE_NUMERICS_SSE2 0
#endif
