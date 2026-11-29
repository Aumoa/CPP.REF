#include "ScenePicking.h"
#include "RenderView.h"
#include "Scene.h"

namespace libe
{
    namespace
    {
        ViewRay MakeSceneRay(const RenderView& view, int32_t x, int32_t y)
        {
            const auto& viewport = view.GetViewport();
            return view.UnprojectPixel(static_cast<float>(x) - viewport.X, static_cast<float>(y) - viewport.Y);
        }
    }

    SharedPtr<Actor> PickSceneActor(Scene& scene, const RenderView& view, int32_t x, int32_t y)
    {
        const auto ray = MakeSceneRay(view, x, y);
        return scene.PickMesh(ray.NearPoint, ray.FarPoint);
    }

    std::optional<Vector3f> FindScenePlacement(Scene& scene, const RenderView& view, int32_t x, int32_t y)
    {
        const auto ray = MakeSceneRay(view, x, y);
        const auto direction = ray.FarPoint - ray.NearPoint;
        float nearest = 1.0f;
        if (scene.TraceMeshes(ray.NearPoint, direction, nearest))
        {
            return ray.NearPoint + direction * nearest;
        }

        if (direction[1] != 0.0f)
        {
            const float distance = -ray.NearPoint[1] / direction[1];
            if (distance >= 0.0f && distance <= 1.0f)
            {
                const auto position = ray.NearPoint + direction * distance;
                return Vector3f(position[0], 0.0f, position[2]);
            }
        }
        return std::nullopt;
    }
}
