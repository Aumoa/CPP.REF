#pragma once

#include "Vector.h"
#include <memory>

namespace libe
{
    struct ColorTexture;

    struct ProjectedDecalMaterial
    {
        // Linear RGB and straight alpha. Empty texture uses solid white.
        Vector4f Tint = Vector4f(1.0f);
        std::shared_ptr<const ColorTexture> Texture = nullptr;
    };
}
