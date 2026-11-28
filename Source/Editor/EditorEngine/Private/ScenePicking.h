#pragma once

#include "SharedPtr.h"
#include "Vector.h"
#include <cstdint>
#include <optional>

namespace libe
{
    class Actor;
    class RenderView;
    class Scene;

    // Pixel coordinates must be inside the view. Returns the nearest visible mesh owner.
    SharedPtr<Actor> PickSceneActor(Scene& scene, const RenderView& view, int32_t x, int32_t y);

    // Place on the nearest mesh surface, or on the world XZ plane if there is no mesh hit.
    std::optional<Vector3f> FindScenePlacement(Scene& scene, const RenderView& view, int32_t x, int32_t y);
}
