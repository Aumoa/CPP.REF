#pragma once

#include "Matrix.h"
#include "RhiViewport.h"
#include <array>
#include <cmath>
#include <numbers>

namespace libe
{
    inline std::array<float, 16> MakeViewRayConstants(const RhiViewport& viewport, const Matrix4x4f& view,
        const Matrix4x4f& projection) noexcept
    {
        // Orthographic sky uses a directional backdrop with a 60-degree vertical field of view.
        const bool perspective = projection[2][3] != 0.0f;
        const auto up = perspective ? 1.0f / projection[1][1] : std::tan(std::numbers::pi_v<float> / 6.0f);
        const auto right = perspective ? 1.0f / projection[0][0] : up * viewport.Width / viewport.Height;
        return
        {
            view[0][0] * right, view[1][0] * right, view[2][0] * right, 0.0f,
            view[0][1] * up, view[1][1] * up, view[2][1] * up, 0.0f,
            -view[0][2], -view[1][2], -view[2][2], 0.0f,
        };
    }
}
