#if defined(_WIN32)
#include "Matrix.h"
#pragma push_macro("TEXT")
#undef TEXT
#include <DirectXMath.h>
#include <Windows.h>
#pragma pop_macro("TEXT")

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstdint>
#include <cstring>
#include <cstddef>
#include <chrono>
#include <iomanip>
#include <iostream>
#include <memory>
#include <random>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

namespace
{
    using namespace DirectX;
    using Clock = std::chrono::steady_clock;

    enum class Operation
    {
        AddScale,
        Dot,
        Cross,
        MatrixVector,
        MatrixMultiply,
        Transpose,
    };

    enum class Backend
    {
        Generic,
        Unrolled,
        Sse2,
        DirectXMath,
    };

    template<class Action, std::size_t... Index>
    __forceinline constexpr void Each(Action&& action, std::index_sequence<Index...>)
    {
        (action(std::integral_constant<std::size_t, Index>()), ...);
    }

    template<std::size_t N, class Action>
    __forceinline constexpr void Unroll(Action&& action)
    {
        Each(std::forward<Action>(action), std::make_index_sequence<N>());
    }

    template<std::size_t N>
    using Vec = libe::Vector<float, N>;

    template<std::size_t N>
    using Mat = libe::Matrix<float, N, N>;

    template<std::size_t N>
    using DxVec = std::conditional_t<N == 3, XMFLOAT3, XMFLOAT4>;

    template<std::size_t N>
    using DxMat = std::conditional_t<N == 3, XMFLOAT3X3, XMFLOAT4X4>;

    template<std::size_t N>
    __forceinline __m128 Load(const Vec<N>& vector)
    {
        static_assert(N == 3 || N == 4);
        if constexpr (N == 4)
        {
            return _mm_loadu_ps(vector.Values.data());
        }
        else
        {
            // Read exactly 12 bytes, including when this is the last object on a page.
            std::uint64_t xy;
            std::memcpy(&xy, vector.Values.data(), sizeof(xy));
            const auto low = _mm_castsi128_ps(_mm_cvtsi64_si128(std::bit_cast<std::int64_t>(xy)));
            return _mm_movelh_ps(low, _mm_load_ss(&vector[2]));
        }
    }

    template<std::size_t N>
    __forceinline Vec<N> Store(__m128 value)
    {
        Vec<N> result;
        if constexpr (N == 4)
        {
            _mm_storeu_ps(result.Values.data(), value);
        }
        else
        {
            const auto xy = _mm_cvtsi128_si64(_mm_castps_si128(value));
            std::memcpy(result.Values.data(), &xy, sizeof(xy));
            _mm_store_ss(&result[2], _mm_shuffle_ps(value, value, _MM_SHUFFLE(2, 2, 2, 2)));
        }

        return result;
    }

    template<std::size_t Row, std::size_t N>
    __forceinline __m128 LoadRow(const Mat<N>& matrix)
    {
        static_assert(sizeof(Mat<N>) == sizeof(float) * N * N);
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
            return Load(matrix[Row]);
        }
    }

    template<std::size_t Row, std::size_t N>
    __forceinline void StoreRow(Mat<N>& matrix, __m128 value)
    {
        static_assert(std::is_trivially_copyable_v<Mat<N>>);
        static_assert(sizeof(Mat<N>) == sizeof(float) * N * N);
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

    template<std::size_t N>
    __m128 LoadDx(const DxVec<N>& vector)
    {
        if constexpr (N == 3)
        {
            return XMLoadFloat3(&vector);
        }
        else
        {
            return XMLoadFloat4(&vector);
        }
    }

    template<std::size_t N>
    void StoreDx(DxVec<N>& output, __m128 value)
    {
        if constexpr (N == 3)
        {
            XMStoreFloat3(&output, value);
        }
        else
        {
            XMStoreFloat4(&output, value);
        }
    }

    template<std::size_t N>
    XMMATRIX LoadDx(const DxMat<N>& matrix)
    {
        if constexpr (N == 3)
        {
            return XMLoadFloat3x3(&matrix);
        }
        else
        {
            return XMLoadFloat4x4(&matrix);
        }
    }

    template<std::size_t N>
    void StoreDx(DxMat<N>& output, FXMMATRIX matrix)
    {
        if constexpr (N == 3)
        {
            XMStoreFloat3x3(&output, matrix);
        }
        else
        {
            XMStoreFloat4x4(&output, matrix);
        }
    }

    template<std::size_t N, std::size_t Column>
    __forceinline float ScalarColumn(const Mat<N>& matrix, const Vec<N>& vector)
    {
        float sum = vector[0] * matrix[0][Column] + vector[1] * matrix[1][Column] + vector[2] * matrix[2][Column];
        if constexpr (N == 4)
        {
            sum += vector[3] * matrix[3][Column];
        }

        return sum;
    }

    template<std::size_t N>
    __forceinline Vec<N> UnrolledTransform(const Mat<N>& matrix, const Vec<N>& vector)
    {
        if constexpr (N == 3)
        {
            return Vec<N>(ScalarColumn<N, 0>(matrix, vector), ScalarColumn<N, 1>(matrix, vector), ScalarColumn<N, 2>(matrix, vector));
        }
        else
        {
            return Vec<N>(ScalarColumn<N, 0>(matrix, vector), ScalarColumn<N, 1>(matrix, vector),
                ScalarColumn<N, 2>(matrix, vector), ScalarColumn<N, 3>(matrix, vector));
        }
    }

    template<std::size_t N>
    __forceinline Vec<N> SimdTransform(const Mat<N>& matrix, const Vec<N>& vector)
    {
        auto sum = _mm_mul_ps(_mm_set1_ps(vector[0]), LoadRow<0>(matrix));
        Unroll<N - 1>([&](auto index)
        {
            constexpr auto row = decltype(index)::value + 1;
            sum = _mm_add_ps(sum, _mm_mul_ps(_mm_set1_ps(vector[row]), LoadRow<row>(matrix)));
        });
        return Store<N>(sum);
    }

    template<std::size_t N>
    __forceinline Mat<N> SimdMultiply(const Mat<N>& left, const Mat<N>& right)
    {
        const auto row0 = LoadRow<0>(right);
        const auto row1 = LoadRow<1>(right);
        const auto row2 = LoadRow<2>(right);
        Mat<N> result;
        Unroll<N>([&](auto row)
        {
            auto sum = _mm_mul_ps(_mm_set1_ps(left[row][0]), row0);
            sum = _mm_add_ps(sum, _mm_mul_ps(_mm_set1_ps(left[row][1]), row1));
            sum = _mm_add_ps(sum, _mm_mul_ps(_mm_set1_ps(left[row][2]), row2));
            if constexpr (N == 4)
            {
                sum = _mm_add_ps(sum, _mm_mul_ps(_mm_set1_ps(left[row][3]), LoadRow<3>(right)));
            }

            StoreRow<decltype(row)::value>(result, sum);
        });
        return result;
    }

    template<std::size_t N>
    __forceinline Mat<N> SimdTranspose(const Mat<N>& matrix)
    {
        if constexpr (N == 3)
        {
            auto row0 = _mm_set_ps(0, matrix[0][2], matrix[0][1], matrix[0][0]);
            auto row1 = _mm_set_ps(0, matrix[1][2], matrix[1][1], matrix[1][0]);
            auto row2 = _mm_set_ps(0, matrix[2][2], matrix[2][1], matrix[2][0]);
            auto row3 = _mm_setzero_ps();
            _MM_TRANSPOSE4_PS(row0, row1, row2, row3);
            Mat<N> result;
            _mm_store_ss(&result[0][0], row0);
            _mm_store_ss(&result[0][1], _mm_shuffle_ps(row0, row0, _MM_SHUFFLE(1, 1, 1, 1)));
            _mm_store_ss(&result[0][2], _mm_shuffle_ps(row0, row0, _MM_SHUFFLE(2, 2, 2, 2)));
            _mm_store_ss(&result[1][0], row1);
            _mm_store_ss(&result[1][1], _mm_shuffle_ps(row1, row1, _MM_SHUFFLE(1, 1, 1, 1)));
            _mm_store_ss(&result[1][2], _mm_shuffle_ps(row1, row1, _MM_SHUFFLE(2, 2, 2, 2)));
            _mm_store_ss(&result[2][0], row2);
            _mm_store_ss(&result[2][1], _mm_shuffle_ps(row2, row2, _MM_SHUFFLE(1, 1, 1, 1)));
            _mm_store_ss(&result[2][2], _mm_shuffle_ps(row2, row2, _MM_SHUFFLE(2, 2, 2, 2)));
            return result;
        }
        else
        {
            auto row0 = LoadRow<0>(matrix);
            auto row1 = LoadRow<1>(matrix);
            auto row2 = LoadRow<2>(matrix);
            auto row3 = LoadRow<3>(matrix);
            _MM_TRANSPOSE4_PS(row0, row1, row2, row3);
            Mat<N> result;
            StoreRow<0>(result, row0);
            StoreRow<1>(result, row1);
            StoreRow<2>(result, row2);
            StoreRow<3>(result, row3);
            return result;
        }
    }

    template<std::size_t N>
    struct Data
    {
        std::vector<Vec<N>> A;
        std::vector<Vec<N>> B;
        std::vector<Mat<N>> MatricesA;
        std::vector<Mat<N>> MatricesB;
        std::vector<DxVec<N>> DxA;
        std::vector<DxVec<N>> DxB;
        std::vector<DxMat<N>> DxMatricesA;
        std::vector<DxMat<N>> DxMatricesB;

        Data(std::size_t count, unsigned seed)
        {
            std::mt19937 random(seed);
            std::uniform_real_distribution<float> distribution(-4, 4);
            for (std::size_t index = 0; index < count; ++index)
            {
                Vec<N> a;
                Vec<N> b;
                Mat<N> ma;
                Mat<N> mb;
                DxMat<N> dxMA;
                DxMat<N> dxMB;
                for (std::size_t row = 0; row < N; ++row)
                {
                    a[row] = distribution(random);
                    b[row] = distribution(random);
                    for (std::size_t column = 0; column < N; ++column)
                    {
                        dxMA.m[row][column] = ma[row][column] = distribution(random);
                        dxMB.m[row][column] = mb[row][column] = distribution(random);
                    }
                }

                A.push_back(a);
                B.push_back(b);
                MatricesA.push_back(ma);
                MatricesB.push_back(mb);
                DxA.emplace_back();
                DxB.emplace_back();
                StoreDx<N>(DxA.back(), Load(a));
                StoreDx<N>(DxB.back(), Load(b));
                DxMatricesA.push_back(dxMA);
                DxMatricesB.push_back(dxMB);
            }
        }
    };

    template<std::size_t N>
    struct Output
    {
        std::vector<float> Scalars;
        std::vector<Vec<N>> Vectors;
        std::vector<Mat<N>> Matrices;
        std::vector<DxVec<N>> DxVectors;
        std::vector<DxMat<N>> DxMatrices;

        explicit Output(std::size_t count)
            : Scalars(count)
            , Vectors(count)
            , Matrices(count)
            , DxVectors(count)
            , DxMatrices(count)
        {
        }
    };

    template<std::size_t N, Operation Op, Backend Mode>
    __declspec(noinline) void Kernel(const Data<N>& data, Output<N>& output)
    {
        const auto count = Mode == Backend::DirectXMath ? data.DxA.size() : data.A.size();
        for (std::size_t index = 0; index < count; ++index)
        {
            if constexpr (Op == Operation::Dot)
            {
                const auto& a = data.A[index];
                const auto& b = data.B[index];
                float value;
                if constexpr (Mode == Backend::Generic)
                {
                    value = Vec<N>::Dot(a, b);
                }
                else if constexpr (Mode == Backend::Unrolled)
                {
                    value = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
                    if constexpr (N == 4)
                    {
                        value += a[3] * b[3];
                    }
                }
                else if constexpr (Mode == Backend::Sse2)
                {
                    const auto products = _mm_mul_ps(Load(a), Load(b));
                    value = _mm_cvtss_f32(products);
                    Unroll<N - 1>([&](auto indexLane)
                    {
                        constexpr int lane = int(decltype(indexLane)::value) + 1;
                        value += _mm_cvtss_f32(_mm_shuffle_ps(products, products, _MM_SHUFFLE(lane, lane, lane, lane)));
                    });
                }
                else if constexpr (N == 3)
                {
                    value = XMVectorGetX(XMVector3Dot(LoadDx<N>(data.DxA[index]), LoadDx<N>(data.DxB[index])));
                }
                else
                {
                    value = XMVectorGetX(XMVector4Dot(LoadDx<N>(data.DxA[index]), LoadDx<N>(data.DxB[index])));
                }

                output.Scalars[index] = value;
            }
            else if constexpr (Mode == Backend::DirectXMath)
            {
                if constexpr (Op == Operation::MatrixMultiply)
                {
                    StoreDx<N>(output.DxMatrices[index], XMMatrixMultiply(LoadDx<N>(data.DxMatricesA[index]), LoadDx<N>(data.DxMatricesB[index])));
                }
                else if constexpr (Op == Operation::Transpose)
                {
                    StoreDx<N>(output.DxMatrices[index], XMMatrixTranspose(LoadDx<N>(data.DxMatricesA[index])));
                }
                else
                {
                    const auto a = LoadDx<N>(data.DxA[index]);
                    const auto b = LoadDx<N>(data.DxB[index]);
                    XMVECTOR value;
                    if constexpr (Op == Operation::AddScale)
                    {
                        value = XMVectorAdd(a, XMVectorScale(b, 0.75f));
                    }
                    else if constexpr (Op == Operation::Cross)
                    {
                        value = XMVector3Cross(a, b);
                    }
                    else if constexpr (N == 3)
                    {
                        value = XMVector3TransformNormal(a, LoadDx<N>(data.DxMatricesA[index]));
                    }
                    else
                    {
                        value = XMVector4Transform(a, LoadDx<N>(data.DxMatricesA[index]));
                    }

                    StoreDx<N>(output.DxVectors[index], value);
                }
            }
            else if constexpr (Op == Operation::MatrixMultiply)
            {
                if constexpr (Mode == Backend::Generic)
                {
                    output.Matrices[index] = data.MatricesA[index] * data.MatricesB[index];
                }
                else if constexpr (Mode == Backend::Sse2)
                {
                    output.Matrices[index] = SimdMultiply(data.MatricesA[index], data.MatricesB[index]);
                }
                else
                {
                    Mat<N> value;
                    value[0] = UnrolledTransform(data.MatricesB[index], data.MatricesA[index][0]);
                    value[1] = UnrolledTransform(data.MatricesB[index], data.MatricesA[index][1]);
                    value[2] = UnrolledTransform(data.MatricesB[index], data.MatricesA[index][2]);
                    if constexpr (N == 4)
                    {
                        value[3] = UnrolledTransform(data.MatricesB[index], data.MatricesA[index][3]);
                    }

                    output.Matrices[index] = value;
                }
            }
            else if constexpr (Op == Operation::Transpose)
            {
                if constexpr (Mode == Backend::Generic)
                {
                    output.Matrices[index] = data.MatricesA[index].Transposed();
                }
                else if constexpr (Mode == Backend::Sse2)
                {
                    output.Matrices[index] = SimdTranspose(data.MatricesA[index]);
                }
                else
                {
                    Mat<N> value;
                    Unroll<N>([&](auto row)
                    {
                        Unroll<N>([&](auto column)
                        {
                            value[row][column] = data.MatricesA[index][column][row];
                        });
                    });
                    output.Matrices[index] = value;
                }
            }
            else
            {
                const auto& a = data.A[index];
                const auto& b = data.B[index];
                Vec<N> value;
                if constexpr (Op == Operation::MatrixVector)
                {
                    if constexpr (Mode == Backend::Generic)
                    {
                        value = data.MatricesA[index].TransformVector(a);
                    }
                    else if constexpr (Mode == Backend::Sse2)
                    {
                        value = SimdTransform(data.MatricesA[index], a);
                    }
                    else
                    {
                        value = UnrolledTransform(data.MatricesA[index], a);
                    }
                }
                else if constexpr (Op == Operation::AddScale)
                {
                    if constexpr (Mode == Backend::Generic)
                    {
                        value = a + b * 0.75f;
                    }
                    else if constexpr (Mode == Backend::Sse2)
                    {
                        value = Store<N>(_mm_add_ps(Load(a), _mm_mul_ps(Load(b), _mm_set1_ps(0.75f))));
                    }
                    else
                    {
                        if constexpr (N == 3)
                        {
                            value = Vec<N>(a[0] + b[0] * 0.75f, a[1] + b[1] * 0.75f, a[2] + b[2] * 0.75f);
                        }
                        else
                        {
                            value = Vec<N>(a[0] + b[0] * 0.75f, a[1] + b[1] * 0.75f,
                                a[2] + b[2] * 0.75f, a[3] + b[3] * 0.75f);
                        }
                    }
                }
                else if constexpr (Mode == Backend::Sse2)
                {
                    const auto av = Load(a);
                    const auto bv = Load(b);
                    const auto ayzx = _mm_shuffle_ps(av, av, _MM_SHUFFLE(3, 0, 2, 1));
                    const auto azxy = _mm_shuffle_ps(av, av, _MM_SHUFFLE(3, 1, 0, 2));
                    const auto byzx = _mm_shuffle_ps(bv, bv, _MM_SHUFFLE(3, 0, 2, 1));
                    const auto bzxy = _mm_shuffle_ps(bv, bv, _MM_SHUFFLE(3, 1, 0, 2));
                    value = Store<N>(_mm_sub_ps(_mm_mul_ps(ayzx, bzxy), _mm_mul_ps(azxy, byzx)));
                }
                else
                {
                    value = Vec<N>::Cross(a, b);
                }

                output.Vectors[index] = value;
            }
        }
    }

    template<std::size_t N, Operation Op>
    double ValidateAndChecksum(const Data<N>& data, const Output<N>& output, bool dx)
    {
        double checksum = 0;
        auto check = [&](float actual, double expected)
        {
            if (!std::isfinite(actual) || std::abs(double(actual) - expected) > 1e-4 * std::max(1.0, std::abs(expected)))
            {
                throw std::runtime_error("Specialization failed the independent double-precision reference.");
            }

            checksum += actual;
        };
        for (std::size_t index = 0; index < data.A.size(); ++index)
        {
            if constexpr (Op == Operation::Dot)
            {
                double expected = 0;
                for (std::size_t lane = 0; lane < N; ++lane)
                {
                    expected += double(data.A[index][lane]) * data.B[index][lane];
                }

                check(output.Scalars[index], expected);
            }
            else if constexpr (Op == Operation::MatrixMultiply || Op == Operation::Transpose)
            {
                for (std::size_t row = 0; row < N; ++row)
                {
                    for (std::size_t column = 0; column < N; ++column)
                    {
                        double expected = 0;
                        if constexpr (Op == Operation::Transpose)
                        {
                            expected = data.MatricesA[index][column][row];
                        }
                        else
                        {
                            for (std::size_t inner = 0; inner < N; ++inner)
                            {
                                expected += double(data.MatricesA[index][row][inner]) * data.MatricesB[index][inner][column];
                            }
                        }

                        check(dx ? output.DxMatrices[index].m[row][column] : output.Matrices[index][row][column], expected);
                    }
                }
            }
            else
            {
                Vec<N> actual = output.Vectors[index];
                if (dx)
                {
                    actual = Store<N>(LoadDx<N>(output.DxVectors[index]));
                }

                for (std::size_t lane = 0; lane < N; ++lane)
                {
                    const auto& a = data.A[index];
                    const auto& b = data.B[index];
                    double expected = 0;
                    if constexpr (Op == Operation::AddScale)
                    {
                        expected = double(a[lane]) + double(b[lane]) * 0.75;
                    }
                    else if constexpr (Op == Operation::Cross)
                    {
                        const auto next = (lane + 1) % 3;
                        const auto last = (lane + 2) % 3;
                        expected = double(a[next]) * b[last] - double(a[last]) * b[next];
                    }
                    else
                    {
                        for (std::size_t row = 0; row < N; ++row)
                        {
                            expected += double(a[row]) * data.MatricesA[index][row][lane];
                        }
                    }

                    check(actual[lane], expected);
                }
            }
        }

        return checksum;
    }

    template<std::size_t N, Operation Op>
    void Compare(const char* name, const Data<N>& data, unsigned samples, double& checksum)
    {
        using Function = void (*)(const Data<N>&, Output<N>&);
        const std::array<Function, 4> functions
        {
            Kernel<N, Op, Backend::Generic>, Kernel<N, Op, Backend::Unrolled>,
            Kernel<N, Op, Backend::Sse2>, Kernel<N, Op, Backend::DirectXMath>
        };
        const std::array<const char*, 4> names
        {
            "Production", "Unrolled", "SSE2", "DirectXMath"
        };
        std::vector<Output<N>> outputs;
        for (std::size_t backend = 0; backend < 4; ++backend)
        {
            outputs.emplace_back(data.A.size());
            functions[backend](data, outputs.back());
            checksum += ValidateAndChecksum<N, Op>(data, outputs.back(), backend == 3);
        }

        auto measure = [&](std::size_t backend, std::size_t rounds)
        {
            const auto start = Clock::now();
            for (std::size_t round = 0; round < rounds; ++round)
            {
                std::atomic_signal_fence(std::memory_order_seq_cst);
                functions[backend](data, outputs[backend]);
            }

            std::atomic_signal_fence(std::memory_order_seq_cst);
            return std::chrono::duration<double>(Clock::now() - start).count();
        };
        std::array<std::size_t, 4> rounds
        {
            1, 1, 1, 1
        };
        std::array<std::vector<double>, 4> times;
        for (std::size_t backend = 0; backend < 4; ++backend)
        {
            while (measure(backend, rounds[backend]) < 0.02 && rounds[backend] < (1u << 20))
            {
                rounds[backend] *= 2;
            }
        }

        for (unsigned sample = 0; sample < samples; ++sample)
        {
            for (std::size_t offset = 0; offset < 4; ++offset)
            {
                const auto backend = (sample + offset) % 4;
                functions[backend](data, outputs[backend]);
                const auto elapsed = measure(backend, rounds[backend]);
                times[backend].push_back(elapsed * 1e9 / (double(rounds[backend]) * double(data.A.size())));
                checksum += ValidateAndChecksum<N, Op>(data, outputs[backend], backend == 3);
            }
        }

        for (auto& values : times)
        {
            std::sort(values.begin(), values.end());
        }

        const double baseline = times[0][samples / 2];
        for (std::size_t backend = 0; backend < 4; ++backend)
        {
            const auto& values = times[backend];
            std::cout << name << ',' << N << ',' << names[backend] << ',' << values[samples / 2]
                << ',' << values.front() << ',' << values.back() << ',' << baseline / values[samples / 2]
                << ',' << rounds[backend] << '\n';
        }
    }

    __declspec(noinline) void GuardedVectorAdd(Vec<3>& vector)
    {
        vector = Store<3>(_mm_add_ps(Load(vector), _mm_set1_ps(1)));
    }

    __declspec(noinline) void GuardedMatrixOperations(Mat<3>& matrix)
    {
        matrix = SimdMultiply(matrix, matrix);
        matrix = SimdTranspose(matrix);
    }

    __declspec(noinline) void GuardedProductionVector(Vec<3>& vector)
    {
        vector = (vector + Vec<3>(1)) * 2.0f;
        vector = vector.Normalized();
    }

    __declspec(noinline) void GuardedProductionMatrix(Mat<3>& matrix)
    {
        matrix = (matrix * matrix).Transposed();
        matrix = matrix.Inverse();
        if (matrix.Determinant() != 1.0f)
        {
            throw std::runtime_error("Guarded production determinant failed.");
        }
    }

    void CheckGuardPages()
    {
        SYSTEM_INFO info;
        GetSystemInfo(&info);
        auto* memory = static_cast<std::byte*>(VirtualAlloc(nullptr, 2 * info.dwPageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        if (memory == nullptr)
        {
            throw std::runtime_error("Guard-page allocation failed.");
        }

        auto release = [](std::byte* pointer)
        {
            VirtualFree(pointer, 0, MEM_RELEASE);
        };
        std::unique_ptr<std::byte, decltype(release)> region(memory, release);
        DWORD previous = 0;
        if (!VirtualProtect(memory + info.dwPageSize, info.dwPageSize, PAGE_NOACCESS, &previous))
        {
            throw std::runtime_error("Guard-page protection failed.");
        }

        auto* end = memory + info.dwPageSize;
        auto* vector = new (end - sizeof(Vec<3>)) Vec<3>(1, 2, 3);
        GuardedVectorAdd(*vector);
        if (*vector != Vec<3>(2, 3, 4))
        {
            throw std::runtime_error("Guarded Vector3 result failed.");
        }

        GuardedProductionVector(*vector);
        if (!vector->NearlyEquals(Vec<3>(3, 4, 5).Normalized()))
        {
            throw std::runtime_error("Guarded production Vector3 result failed.");
        }

        std::destroy_at(vector);
        auto* matrix = new (end - sizeof(Mat<3>)) Mat<3>(Mat<3>::Identity());
        GuardedMatrixOperations(*matrix);
        if (*matrix != Mat<3>::Identity())
        {
            throw std::runtime_error("Guarded Matrix3 result failed.");
        }

        GuardedProductionMatrix(*matrix);
        if (*matrix != Mat<3>::Identity())
        {
            throw std::runtime_error("Guarded production Matrix3 result failed.");
        }

        std::destroy_at(matrix);
        std::cout << "# packed-boundary-guard-pages=passed\n";
    }

    template<std::size_t N>
    void Run(std::size_t count, unsigned samples, unsigned seed, double& checksum)
    {
        static_assert(sizeof(Vec<N>) == sizeof(float) * N);
        static_assert(sizeof(Mat<N>) == sizeof(float) * N * N);
        static_assert(sizeof(DxVec<N>) == sizeof(Vec<N>));
        static_assert(sizeof(DxMat<N>) == sizeof(Mat<N>));
        const Data<N> data(count, seed);
        Compare<N, Operation::AddScale>("AddScale", data, samples, checksum);
        Compare<N, Operation::Dot>("Dot", data, samples, checksum);
        if constexpr (N == 3)
        {
            Compare<N, Operation::Cross>("Cross", data, samples, checksum);
        }

        Compare<N, Operation::MatrixVector>("MatrixVector", data, samples, checksum);
        Compare<N, Operation::MatrixMultiply>("MatrixMultiply", data, samples, checksum);
        Compare<N, Operation::Transpose>("Transpose", data, samples, checksum);
    }
}

int RunSpecializationBenchmarks(std::size_t count, unsigned samples, unsigned seed)
{
    CheckGuardPages();
    std::cout << "# mode=specializations; packed vectors/matrices; finite signed inputs; prototype paths\n"
        << "case,dimension,backend,median_ns,min_ns,max_ns,speedup_over_production,rounds\n"
        << std::fixed << std::setprecision(3);
    double checksum = 0;
    Run<3>(count, samples, seed, checksum);
    Run<4>(count, samples, seed, checksum);
    std::cout << "# double-reference-correctness=passed; checksum=" << checksum << '\n';
    return 0;
}
#endif
