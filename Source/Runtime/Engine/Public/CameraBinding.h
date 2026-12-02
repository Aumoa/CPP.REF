#pragma once

#include "Camera.h"

namespace libe::bindings
{
    inline int32_t CameraProjectionToBoundary(CameraProjection value) noexcept
    {
        return static_cast<int32_t>(value);
    }

    inline CameraProjection CameraProjectionFromBoundary(int32_t value) noexcept
    {
        return static_cast<CameraProjection>(value);
    }
}
