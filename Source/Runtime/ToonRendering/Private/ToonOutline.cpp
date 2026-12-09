#include "ToonOutline.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace libe
{
    uint32_t GetToonOutlineSizeDeficit(const Vector3f& boundsMinimum, const Vector3f& boundsMaximum,
        const Matrix4x4f& localToClip, uint32_t viewportWidth, uint32_t viewportHeight) noexcept
    {
        constexpr float kFullOutlineSizePixels = 180.0f;
        constexpr uint32_t kMaxOutlineSizeDeficit = 127;
        const float infinity = std::numeric_limits<float>::infinity();
        Vector2f minimum(infinity);
        Vector2f maximum(-infinity);
        for (uint32_t corner = 0; corner < 8; ++corner)
        {
            const auto clip = localToClip.TransformVector(Vector4f(
                (corner & 1) ? boundsMaximum[0] : boundsMinimum[0],
                (corner & 2) ? boundsMaximum[1] : boundsMinimum[1],
                (corner & 4) ? boundsMaximum[2] : boundsMinimum[2], 1.0f));
            if (clip[3] <= 0.0f || clip[2] <= 0.0f)
            {
                // A bounds box crossing the near plane should keep the full outline.
                return 0;
            }
            for (std::size_t axis = 0; axis < 2; ++axis)
            {
                const float coordinate = clip[axis] / clip[3];
                minimum[axis] = std::min(minimum[axis], coordinate);
                maximum[axis] = std::max(maximum[axis], coordinate);
            }
        }
        const float width = (maximum[0] - minimum[0]) * static_cast<float>(viewportWidth) * 0.5f;
        const float height = (maximum[1] - minimum[1]) * static_cast<float>(viewportHeight) * 0.5f;
        const float scale = std::min(std::max(width, height) / kFullOutlineSizePixels, 1.0f);
        return static_cast<uint32_t>(std::round((1.0f - scale) * kMaxOutlineSizeDeficit));
    }
}
