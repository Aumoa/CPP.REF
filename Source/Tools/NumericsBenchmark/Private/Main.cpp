#if !defined(_WIN32)
#include <iostream>

int main()
{
    std::cerr << "This benchmark uses the Windows SDK DirectXMath headers; run it on Windows.\n";
    return 1;
}
#else
#include "Matrix.h"
#pragma push_macro("TEXT")
#undef TEXT
#include <DirectXMath.h>
#include <Windows.h>
#pragma pop_macro("TEXT")

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <iomanip>
#include <iostream>
#include <random>
#include <string>
#include <vector>

int RunSpecializationBenchmarks(std::size_t count, unsigned samples, unsigned seed);

namespace
{
    using namespace DirectX;
    using Clock = std::chrono::steady_clock;

    enum class Case
    {
        AddScale3,
        AddScale4,
        AddScale4Unrolled,
        Dot3,
        Normalize3,
        Normalize3Formula,
        RotateUnitInput,
        RotateNormalizeBoth,
        Transform4,
        Multiply4x4,
        Normalize4,
        Length3,
        Length4,
        QuaternionMultiply,
        Affine,
        Inverse4,
        Inverse3,
        Determinant4,
        Determinant3,
    };

    struct Data
    {
        std::vector<libe::Vector4f> A;
        std::vector<libe::Vector4f> B;
        std::vector<libe::Quaternionf> Rotations;
        std::vector<libe::Matrix4x4f> MatricesA;
        std::vector<libe::Matrix4x4f> MatricesB;
        std::vector<XMFLOAT4> DxA;
        std::vector<XMFLOAT4> DxB;
        std::vector<XMFLOAT4> DxRotations;
        std::vector<XMFLOAT4X4> DxMatricesA;
        std::vector<XMFLOAT4X4> DxMatricesB;
        std::vector<libe::Matrix4x4f> Conditioned;
        std::vector<libe::Matrix3x3f> Conditioned3;
        std::vector<XMFLOAT4X4> DxConditioned;
        std::vector<XMFLOAT3X3> DxConditioned3;
    };

    struct Results
    {
        std::vector<XMFLOAT4> Vectors;
        std::vector<XMFLOAT4X4> Matrices;
        std::vector<XMFLOAT3X3> Matrices3;

        explicit Results(std::size_t count)
            : Vectors(count)
            , Matrices(count)
            , Matrices3(count)
        {
        }
    };

    struct Statistics
    {
        double Min;
        double Median;
        double Max;
    };

    Data MakeData(std::size_t count, unsigned seed)
    {
        Data data;
        std::mt19937 random(seed);
        std::uniform_real_distribution<float> distribution(0.25f, 4.0f);
        for (std::size_t index = 0; index < count; ++index)
        {
            const libe::Vector4f a(distribution(random), distribution(random), distribution(random), distribution(random));
            const libe::Vector4f b(distribution(random), distribution(random), distribution(random), distribution(random));
            const auto rotation = libe::Quaternionf::FromAxisAngle(libe::Vector3f(a[0], a[1], a[2]), b[0]);
            libe::Matrix4x4f matrixA;
            libe::Matrix4x4f matrixB;
            XMFLOAT4X4 dxMatrixA;
            XMFLOAT4X4 dxMatrixB;
            for (std::size_t row = 0; row < 4; ++row)
            {
                for (std::size_t column = 0; column < 4; ++column)
                {
                    matrixA[row][column] = distribution(random) - 2.0f;
                    matrixB[row][column] = distribution(random) - 2.0f;
                    dxMatrixA.m[row][column] = matrixA[row][column];
                    dxMatrixB.m[row][column] = matrixB[row][column];
                }
            }

            auto conditioned = matrixA;
            libe::Matrix3x3f conditioned3;
            for (std::size_t row = 0; row < 4; ++row)
            {
                conditioned[row][row] += 8.0f;
                if (row < 3)
                {
                    for (std::size_t column = 0; column < 3; ++column)
                    {
                        conditioned3[row][column] = conditioned[row][column];
                    }
                }
            }

            data.Conditioned.push_back(conditioned);
            data.Conditioned3.push_back(conditioned3);
            data.DxConditioned.push_back(std::bit_cast<XMFLOAT4X4>(conditioned));
            data.DxConditioned3.push_back(std::bit_cast<XMFLOAT3X3>(conditioned3));
            data.A.push_back(a);
            data.B.push_back(b);
            data.Rotations.push_back(rotation);
            data.MatricesA.push_back(matrixA);
            data.MatricesB.push_back(matrixB);
            data.DxA.emplace_back(a[0], a[1], a[2], a[3]);
            data.DxB.emplace_back(b[0], b[1], b[2], b[3]);
            data.DxRotations.emplace_back(rotation.Imaginary[0], rotation.Imaginary[1], rotation.Imaginary[2], rotation.W);
            data.DxMatricesA.push_back(dxMatrixA);
            data.DxMatricesB.push_back(dxMatrixB);
        }

        return data;
    }

    template<Case Operation>
    __declspec(noinline) void LibeKernel(const Data& data, Results& output)
    {
        for (std::size_t index = 0; index < data.A.size(); ++index)
        {
            if constexpr (Operation == Case::Inverse4 || Operation == Case::Affine)
            {
                if constexpr (Operation == Case::Inverse4)
                {
                    output.Matrices[index] = std::bit_cast<XMFLOAT4X4>(data.Conditioned[index].Inverse());
                }
                else
                {
                    const libe::Vector3f position(data.A[index][0], data.A[index][1], data.A[index][2]);
                    const libe::Vector3f scale(data.B[index][0], data.B[index][1], data.B[index][2]);
                    output.Matrices[index] = std::bit_cast<XMFLOAT4X4>(
                        libe::Matrix4x4f::AffineTransformation(position, scale, data.Rotations[index]));
                }
            }
            else if constexpr (Operation == Case::Inverse3)
            {
                output.Matrices3[index] = std::bit_cast<XMFLOAT3X3>(data.Conditioned3[index].Inverse());
            }
            else if constexpr (Operation == Case::Determinant4 || Operation == Case::Determinant3)
            {
                const float value = Operation == Case::Determinant4
                    ? data.Conditioned[index].Determinant() : data.Conditioned3[index].Determinant();
                output.Vectors[index] = XMFLOAT4(value, 0, 0, 0);
            }
            else if constexpr (Operation == Case::Normalize4)
            {
                const auto result = data.A[index].Normalized();
                output.Vectors[index] = XMFLOAT4(result[0], result[1], result[2], result[3]);
            }
            else if constexpr (Operation == Case::QuaternionMultiply)
            {
                const auto& b = data.B[index];
                const auto result = data.Rotations[index] * libe::Quaternionf(b[0], b[1], b[2], b[3]);
                output.Vectors[index] = XMFLOAT4(result.Imaginary[0], result.Imaginary[1], result.Imaginary[2], result.W);
            }
            else if constexpr (Operation == Case::Length3 || Operation == Case::Length4)
            {
                const auto& a = data.A[index];
                const float length = Operation == Case::Length3 ? libe::Vector3f(a[0], a[1], a[2]).Length() : a.Length();
                output.Vectors[index] = XMFLOAT4(length, 0, 0, 0);
            }
            else if constexpr (Operation == Case::Multiply4x4)
            {
                const auto result = data.MatricesA[index] * data.MatricesB[index];
                for (std::size_t row = 0; row < 4; ++row)
                {
                    for (std::size_t column = 0; column < 4; ++column)
                    {
                        output.Matrices[index].m[row][column] = result[row][column];
                    }
                }
            }
            else if constexpr (Operation == Case::AddScale4Unrolled)
            {
                const auto& a = data.A[index];
                const auto& b = data.B[index];
                output.Vectors[index] = XMFLOAT4(
                    a[0] + b[0] * 0.75f, a[1] + b[1] * 0.75f,
                    a[2] + b[2] * 0.75f, a[3] + b[3] * 0.75f);
            }
            else if constexpr (Operation == Case::Transform4 || Operation == Case::AddScale4)
            {
                const auto result = Operation == Case::Transform4
                    ? data.MatricesA[index].TransformVector(data.A[index])
                    : data.A[index] + data.B[index] * 0.75f;
                output.Vectors[index] = XMFLOAT4(result[0], result[1], result[2], result[3]);
            }
            else
            {
                const libe::Vector3f a(data.A[index][0], data.A[index][1], data.A[index][2]);
                const libe::Vector3f b(data.B[index][0], data.B[index][1], data.B[index][2]);
                libe::Vector3f result;
                if constexpr (Operation == Case::AddScale3)
                {
                    result = a + b * 0.75f;
                }
                else if constexpr (Operation == Case::Dot3)
                {
                    result[0] = libe::Vector3f::Dot(a, b);
                }
                else if constexpr (Operation == Case::Normalize3)
                {
                    result = a.Normalized();
                }
                else if constexpr (Operation == Case::Normalize3Formula)
                {
                    // Diagnostic only: intentionally lacks the robust hypot norm.
                    result = a / std::sqrt(a.LengthSquared());
                }
                else
                {
                    result = data.Rotations[index].RotateVector(a);
                }

                output.Vectors[index] = XMFLOAT4(result[0], result[1], result[2], 0);
            }
        }
    }

    template<Case Operation>
    __declspec(noinline) void DirectXKernel(const Data& data, Results& output)
    {
        for (std::size_t index = 0; index < data.DxA.size(); ++index)
        {
            if constexpr (Operation == Case::Inverse4 || Operation == Case::Affine)
            {
                if constexpr (Operation == Case::Inverse4)
                {
                    XMStoreFloat4x4(&output.Matrices[index], XMMatrixInverse(nullptr, XMLoadFloat4x4(&data.DxConditioned[index])));
                }
                else
                {
                    const auto rotation = XMQuaternionNormalize(XMLoadFloat4(&data.DxRotations[index]));
                    XMStoreFloat4x4(&output.Matrices[index], XMMatrixAffineTransformation(
                        XMLoadFloat4(&data.DxB[index]), XMVectorZero(), rotation, XMLoadFloat4(&data.DxA[index])));
                }
            }
            else if constexpr (Operation == Case::Inverse3)
            {
                XMStoreFloat3x3(&output.Matrices3[index], XMMatrixInverse(nullptr, XMLoadFloat3x3(&data.DxConditioned3[index])));
            }
            else if constexpr (Operation == Case::Determinant4 || Operation == Case::Determinant3)
            {
                const auto matrix = Operation == Case::Determinant4 ? XMLoadFloat4x4(&data.DxConditioned[index])
                    : XMLoadFloat3x3(&data.DxConditioned3[index]);
                output.Vectors[index] = XMFLOAT4(XMVectorGetX(XMMatrixDeterminant(matrix)), 0, 0, 0);
            }
            else if constexpr (Operation == Case::Normalize4)
            {
                XMStoreFloat4(&output.Vectors[index], XMVector4Normalize(XMLoadFloat4(&data.DxA[index])));
            }
            else if constexpr (Operation == Case::QuaternionMultiply)
            {
                XMStoreFloat4(&output.Vectors[index], XMQuaternionMultiply(
                    XMLoadFloat4(&data.DxB[index]), XMLoadFloat4(&data.DxRotations[index])));
            }
            else if constexpr (Operation == Case::Length3 || Operation == Case::Length4)
            {
                const auto a = XMLoadFloat4(&data.DxA[index]);
                const auto length = Operation == Case::Length3 ? XMVector3Length(a) : XMVector4Length(a);
                output.Vectors[index] = XMFLOAT4(XMVectorGetX(length), 0, 0, 0);
            }
            else if constexpr (Operation == Case::Multiply4x4)
            {
                const auto result = XMMatrixMultiply(XMLoadFloat4x4(&data.DxMatricesA[index]), XMLoadFloat4x4(&data.DxMatricesB[index]));
                XMStoreFloat4x4(&output.Matrices[index], result);
            }
            else
            {
                const auto a = XMLoadFloat4(&data.DxA[index]);
                const auto b = XMLoadFloat4(&data.DxB[index]);
                XMVECTOR result;
                if constexpr (Operation == Case::AddScale3 || Operation == Case::AddScale4 || Operation == Case::AddScale4Unrolled)
                {
                    result = XMVectorAdd(a, XMVectorScale(b, 0.75f));
                }
                else if constexpr (Operation == Case::Dot3)
                {
                    result = XMVector3Dot(a, b);
                }
                else if constexpr (Operation == Case::Normalize3 || Operation == Case::Normalize3Formula)
                {
                    result = XMVector3Normalize(a);
                }
                else if constexpr (Operation == Case::Transform4)
                {
                    result = XMVector4Transform(a, XMLoadFloat4x4(&data.DxMatricesA[index]));
                }
                else
                {
                    auto rotation = XMLoadFloat4(&data.DxRotations[index]);
                    if constexpr (Operation == Case::RotateNormalizeBoth)
                    {
                        rotation = XMQuaternionNormalize(rotation);
                    }

                    result = XMVector3Rotate(XMVectorSetW(a, 0), rotation);
                }

                XMStoreFloat4(&output.Vectors[index], result);
                if constexpr (Operation == Case::Dot3)
                {
                    output.Vectors[index].y = 0;
                    output.Vectors[index].z = 0;
                }

                if constexpr (Operation != Case::AddScale4 && Operation != Case::AddScale4Unrolled && Operation != Case::Transform4)
                {
                    output.Vectors[index].w = 0;
                }
            }
        }
    }

    using Kernel = void (*)(const Data&, Results&);

    void RequireClose(float left, float right)
    {
        if (!std::isfinite(left) || !std::isfinite(right) ||
            std::abs(left - right) > 1e-4f * std::max(1.0f, std::max(std::abs(left), std::abs(right))))
        {
            throw std::runtime_error("libe/DirectXMath correctness comparison failed.");
        }
    }

    __declspec(noinline) double Checksum(const Results& results, bool matrix, bool matrix3)
    {
        double sum = 0;
        if (matrix3)
        {
            for (const auto& value : results.Matrices3)
            {
                for (const auto& row : value.m)
                {
                    for (float component : row)
                    {
                        sum += component;
                    }
                }
            }
        }
        else if (matrix)
        {
            for (const auto& value : results.Matrices)
            {
                for (const auto& row : value.m)
                {
                    for (float component : row)
                    {
                        sum += component;
                    }
                }
            }
        }
        else
        {
            for (const auto& value : results.Vectors)
            {
                sum += double(value.x) + value.y + value.z + value.w;
            }
        }

        return sum;
    }

    double Measure(Kernel kernel, const Data& data, Results& output, std::size_t rounds)
    {
        const auto start = Clock::now();
        for (std::size_t round = 0; round < rounds; ++round)
        {
            std::atomic_signal_fence(std::memory_order_seq_cst);
            kernel(data, output);
        }

        std::atomic_signal_fence(std::memory_order_seq_cst);
        return std::chrono::duration<double>(Clock::now() - start).count();
    }

    std::size_t Calibrate(Kernel kernel, const Data& data, Results& output)
    {
        std::size_t rounds = 1;
        while (Measure(kernel, data, output, rounds) < 0.02 && rounds < (1u << 20))
        {
            rounds *= 2;
        }

        return rounds;
    }

    Statistics Summarize(std::vector<double> values)
    {
        std::sort(values.begin(), values.end());
        return Statistics
        {
            values.front(), values[values.size() / 2], values.back()
        };
    }

    template<Case Operation>
    void Compare(const char* name, const Data& data, unsigned samples, double& checksum)
    {
        Results libeOutput(data.A.size());
        Results dxOutput(data.A.size());
        LibeKernel<Operation>(data, libeOutput);
        DirectXKernel<Operation>(data, dxOutput);
        constexpr bool matrix = Operation == Case::Multiply4x4 || Operation == Case::Inverse4 || Operation == Case::Affine;
        constexpr bool matrix3 = Operation == Case::Inverse3;
        for (std::size_t index = 0; index < data.A.size(); ++index)
        {
            if constexpr (matrix3)
            {
                for (std::size_t row = 0; row < 3; ++row)
                {
                    for (std::size_t column = 0; column < 3; ++column)
                    {
                        RequireClose(libeOutput.Matrices3[index].m[row][column], dxOutput.Matrices3[index].m[row][column]);
                    }
                }
            }
            else if constexpr (matrix)
            {
                for (std::size_t row = 0; row < 4; ++row)
                {
                    for (std::size_t column = 0; column < 4; ++column)
                    {
                        RequireClose(libeOutput.Matrices[index].m[row][column], dxOutput.Matrices[index].m[row][column]);
                    }
                }
            }
            else
            {
                const auto& left = libeOutput.Vectors[index];
                const auto& right = dxOutput.Vectors[index];
                RequireClose(left.x, right.x);
                RequireClose(left.y, right.y);
                RequireClose(left.z, right.z);
                RequireClose(left.w, right.w);
            }
        }

        const auto libeRounds = Calibrate(LibeKernel<Operation>, data, libeOutput);
        const auto dxRounds = Calibrate(DirectXKernel<Operation>, data, dxOutput);
        std::vector<double> libeTimes;
        std::vector<double> dxTimes;
        for (unsigned sample = 0; sample < samples; ++sample)
        {
            auto runLibe = [&]
            {
                LibeKernel<Operation>(data, libeOutput); // Warm this backend's input/output working set.
                const double elapsed = Measure(LibeKernel<Operation>, data, libeOutput, libeRounds);
                libeTimes.push_back(elapsed * 1e9 / (double(libeRounds) * double(data.A.size())));
                checksum += Checksum(libeOutput, matrix, matrix3);
            };
            auto runDx = [&]
            {
                DirectXKernel<Operation>(data, dxOutput);
                const double elapsed = Measure(DirectXKernel<Operation>, data, dxOutput, dxRounds);
                dxTimes.push_back(elapsed * 1e9 / (double(dxRounds) * double(data.A.size())));
                checksum += Checksum(dxOutput, matrix, matrix3);
            };
            if (sample % 2 == 0)
            {
                runLibe();
                runDx();
            }
            else
            {
                runDx();
                runLibe();
            }
        }

        const auto libe = Summarize(libeTimes);
        const auto dx = Summarize(dxTimes);
        std::cout << name << ',' << libe.Median << ',' << dx.Median << ',' << libe.Median / dx.Median
            << ',' << libe.Min << ',' << libe.Max << ',' << dx.Min << ',' << dx.Max
            << ',' << libeRounds << ',' << dxRounds << '\n';
    }
}

int main(int argc, char** argv)
{
    try
    {
        const auto count = argc > 1 ? std::stoull(argv[1]) : 16384;
        const auto samples = argc > 2 ? std::stoul(argv[2]) : 9;
        const auto seed = argc > 3 ? std::stoul(argv[3]) : 1729;
        const bool specializations = argc == 5 && std::string(argv[4]) == "specializations";
        const bool extended = argc == 5 && std::string(argv[4]) == "extended";
        if (argc > 5 || (argc == 5 && !specializations && !extended) ||
            count < 16 || count > (1u << 20) || samples < 3 || samples > 101 || samples % 2 == 0)
        {
            throw std::invalid_argument(
                "Usage: NumericsBenchmark [count:16..1048576] [odd samples:3..101] [seed] [specializations|extended]");
        }

        std::cout << "# MSVC=" << _MSC_FULL_VER << "; DirectXMath=" << DIRECTX_MATH_VERSION
            << "; count=" << count << "; samples=" << samples << "; seed=" << seed << '\n';
#if defined(_XM_AVX2_INTRINSICS_)
        std::cout << "# DirectXMath ISA=AVX2\n";
#elif defined(_XM_SSE_INTRINSICS_)
        std::cout << "# DirectXMath ISA=SSE/SSE2 baseline\n";
#else
#error This Windows benchmark expects SIMD-enabled DirectXMath.
#endif
        DWORD_PTR processMask = 0;
        DWORD_PTR systemMask = 0;
        if (!GetProcessAffinityMask(GetCurrentProcess(), &processMask, &systemMask) || processMask == 0)
        {
            throw std::runtime_error("Could not query benchmark CPU affinity.");
        }

        const DWORD_PTR selectedCpu = processMask & (~processMask + 1);
        if (SetThreadAffinityMask(GetCurrentThread(), selectedCpu) == 0)
        {
            throw std::runtime_error("Could not pin the benchmark thread.");
        }

        std::cout << "# thread-affinity-mask=0x" << std::hex << selectedCpu << std::dec << '\n';
        if (specializations)
        {
            return RunSpecializationBenchmarks(count, static_cast<unsigned>(samples), static_cast<unsigned>(seed));
        }

        const auto data = MakeData(count, static_cast<unsigned>(seed));
        std::cout << "case,libe_ns,dxmath_ns,libe_over_dx,libe_min,libe_max,dx_min,dx_max,libe_rounds,dx_rounds\n"
            << std::fixed << std::setprecision(3);
        double checksum = 0;
        if (extended)
        {
            Compare<Case::Normalize4>("Normalize4 API", data, static_cast<unsigned>(samples), checksum);
            Compare<Case::Length3>("Length3", data, static_cast<unsigned>(samples), checksum);
            Compare<Case::Length4>("Length4", data, static_cast<unsigned>(samples), checksum);
            Compare<Case::QuaternionMultiply>("Quaternion multiply", data, static_cast<unsigned>(samples), checksum);
            Compare<Case::Affine>("Affine matrix normalized both", data, static_cast<unsigned>(samples), checksum);
            Compare<Case::Determinant3>("Matrix3 determinant", data, static_cast<unsigned>(samples), checksum);
            Compare<Case::Determinant4>("Matrix4 determinant", data, static_cast<unsigned>(samples), checksum);
            Compare<Case::Inverse3>("Matrix3 inverse", data, static_cast<unsigned>(samples), checksum);
            Compare<Case::Inverse4>("Matrix4 inverse", data, static_cast<unsigned>(samples), checksum);
            std::cout << "# correctness=passed; checksum=" << checksum << '\n';
            return 0;
        }

        Compare<Case::AddScale3>("AddScale3", data, static_cast<unsigned>(samples), checksum);
        Compare<Case::AddScale4>("AddScale4", data, static_cast<unsigned>(samples), checksum);
        Compare<Case::AddScale4Unrolled>("AddScale4 unrolled diagnostic", data, static_cast<unsigned>(samples), checksum);
        Compare<Case::Dot3>("Dot3", data, static_cast<unsigned>(samples), checksum);
        Compare<Case::Normalize3>("Normalize3 API", data, static_cast<unsigned>(samples), checksum);
        Compare<Case::Normalize3Formula>("Normalize3 sqrt-dot diagnostic", data, static_cast<unsigned>(samples), checksum);
        Compare<Case::RotateUnitInput>("Rotate unit input", data, static_cast<unsigned>(samples), checksum);
        Compare<Case::RotateNormalizeBoth>("Rotate normalize both", data, static_cast<unsigned>(samples), checksum);
        Compare<Case::Transform4>("Matrix4 vector4", data, static_cast<unsigned>(samples), checksum);
        Compare<Case::Multiply4x4>("Matrix4 multiply", data, static_cast<unsigned>(samples), checksum);
        std::cout << "# correctness=passed; checksum=" << checksum << '\n';
        return 0;
    }
    catch (const std::exception& exception)
    {
        std::cerr << exception.what() << '\n';
        return 1;
    }
}
#endif
