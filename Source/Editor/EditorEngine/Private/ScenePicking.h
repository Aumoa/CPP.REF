#pragma once

#include "SharedPtr.h"
#include <cstdint>

namespace libe
{
    class Actor;
    class RenderView;
    class Scene;

    // Pixel coordinates must be inside the view. Returns the nearest visible mesh owner.
    SharedPtr<Actor> PickSceneActor(Scene& scene, const RenderView& view, int32_t x, int32_t y);
}
