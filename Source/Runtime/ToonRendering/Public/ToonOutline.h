#pragma once

#include "Matrix.h"
#include "Vector.h"

#include <cstdint>

namespace libe
{
    uint32_t GetToonOutlineSizeDeficit(const Vector3f& boundsMinimum, const Vector3f& boundsMaximum,
        const Matrix4x4f& localToClip, uint32_t viewportWidth, uint32_t viewportHeight) noexcept;
}
