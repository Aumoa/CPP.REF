#include "PrimitiveMeshes.h"

#include <cmath>
#include <numbers>
#include <utility>

namespace libe::primitives
{
    namespace
    {
        void AppendQuad(std::vector<StaticMeshVertex>& vertices, std::vector<uint32_t>& indices,
            const Vector3f& center, const Vector3f& right, const Vector3f& up)
        {
            const Vector3f normal = Vector3f::Cross(right, up);
            const Vector3f halfRight = right * 0.5f;
            const Vector3f halfUp = up * 0.5f;
            const auto first = static_cast<uint32_t>(vertices.size());
            vertices.insert(vertices.end(),
            {
                {
                    .Position = center - halfRight - halfUp,
                    .Normal = normal,
                    .Uv = Vector2f(0.0f, 1.0f),
                },
                {
                    .Position = center + halfRight - halfUp,
                    .Normal = normal,
                    .Uv = Vector2f(1.0f, 1.0f),
                },
                {
                    .Position = center + halfRight + halfUp,
                    .Normal = normal,
                    .Uv = Vector2f(1.0f, 0.0f),
                },
                {
                    .Position = center - halfRight + halfUp,
                    .Normal = normal,
                    .Uv = Vector2f(0.0f, 0.0f),
                },
            });
            indices.insert(indices.end(), {first, first + 1, first + 2, first, first + 2, first + 3});
        }
    }

    SharedRef<StaticMeshAsset> CreateBox()
    {
        const Vector3f x(1.0f, 0.0f, 0.0f);
        const Vector3f y(0.0f, 1.0f, 0.0f);
        const Vector3f z(0.0f, 0.0f, 1.0f);
        std::vector<StaticMeshVertex> vertices;
        std::vector<uint32_t> indices;
        vertices.reserve(24);
        indices.reserve(36);

        // Split face vertices so each face has its own normal and UVs.
        AppendQuad(vertices, indices, x * 0.5f, -z, y);
        AppendQuad(vertices, indices, x * -0.5f, z, y);
        AppendQuad(vertices, indices, y * 0.5f, x, -z);
        AppendQuad(vertices, indices, y * -0.5f, x, z);
        AppendQuad(vertices, indices, z * 0.5f, x, y);
        AppendQuad(vertices, indices, z * -0.5f, -x, y);
        return MakeShared<StaticMeshAsset>(std::move(vertices), std::move(indices));
    }

    SharedRef<StaticMeshAsset> CreateSphere()
    {
        constexpr uint32_t kSlices = 32;
        constexpr uint32_t kStacks = 16;
        constexpr uint32_t kRowSize = kSlices + 1;
        constexpr float kPi = std::numbers::pi_v<float>;
        std::vector<StaticMeshVertex> vertices;
        std::vector<uint32_t> indices;
        vertices.reserve(kRowSize * (kStacks + 1));
        indices.reserve(6 * kSlices * (kStacks - 1));

        for (uint32_t stack = 0; stack <= kStacks; ++stack)
        {
            const float v = static_cast<float>(stack) / kStacks;
            const float latitude = v * kPi;
            const bool isPole = stack == 0 || stack == kStacks;
            const float radius = isPole ? 0.0f : std::sin(latitude);
            const float height = std::cos(latitude);

            // Duplicate each row's seam position with U=1 to keep interpolation local.
            for (uint32_t slice = 0; slice <= kSlices; ++slice)
            {
                const float u = static_cast<float>(slice) / kSlices;
                const float longitude = slice == kSlices ? 0.0f : u * 2.0f * kPi;
                const Vector3f normal(radius * std::cos(longitude), height, radius * std::sin(longitude));
                vertices.push_back(
                {
                    .Position = normal * 0.5f,
                    .Normal = normal,
                    .Uv = Vector2f(u, v),
                });
            }
        }

        for (uint32_t stack = 0; stack < kStacks; ++stack)
        {
            for (uint32_t slice = 0; slice < kSlices; ++slice)
            {
                const uint32_t top = stack * kRowSize + slice;
                const uint32_t bottom = top + kRowSize;

                // Each cap quad has two coincident positions at the pole.
                if (stack != 0)
                {
                    indices.insert(indices.end(), {top, top + 1, bottom});
                }
                if (stack + 1 != kStacks)
                {
                    indices.insert(indices.end(), {top + 1, bottom + 1, bottom});
                }
            }
        }

        return MakeShared<StaticMeshAsset>(std::move(vertices), std::move(indices));
    }

    SharedRef<StaticMeshAsset> CreatePlane()
    {
        std::vector<StaticMeshVertex> vertices;
        std::vector<uint32_t> indices;
        AppendQuad(vertices, indices, Vector3f(), Vector3f(1.0f, 0.0f, 0.0f), Vector3f(0.0f, 0.0f, -1.0f));
        return MakeShared<StaticMeshAsset>(std::move(vertices), std::move(indices));
    }
}
