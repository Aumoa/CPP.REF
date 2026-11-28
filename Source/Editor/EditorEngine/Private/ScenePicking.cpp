#include "ScenePicking.h"
#include "RenderView.h"
#include "Scene.h"
#include "StaticMeshComponent.h"

namespace libe
{
    namespace
    {
        Vector3f Unproject(const Matrix4x4f& clipToWorld, float x, float y, float depth) noexcept
        {
            const auto point = clipToWorld.TransformVector(Vector4f(x, y, depth, 1.0f));
            return Vector3f(point[0], point[1], point[2]) / point[3];
        }

        struct SceneRay
        {
            Vector3f Origin;
            Vector3f Direction;
        };

        SceneRay MakeSceneRay(const RenderView& view, int32_t x, int32_t y)
        {
            const auto& viewport = view.GetViewport();
            const float ndcX = 2.0f * (static_cast<float>(x) - viewport.X + 0.5f) / viewport.Width - 1.0f;
            const float ndcY = 1.0f - 2.0f * (static_cast<float>(y) - viewport.Y + 0.5f) / viewport.Height;
            const auto clipToWorld = view.GetViewProjectionMatrix().Inverse();
            const auto origin = Unproject(clipToWorld, ndcX, ndcY, 0.0f);
            return SceneRay
            {
                .Origin = origin,
                .Direction = Unproject(clipToWorld, ndcX, ndcY, 1.0f) - origin,
            };
        }

        // Test both windings, matching the static mesh pipeline. The ray spans the view's depth range.
        void IntersectTriangle(const Vector3f& origin, const Vector3f& ray,
            const Vector3f& a, const Vector3f& b, const Vector3f& c, float& nearest) noexcept
        {
            const auto edge1 = b - a;
            const auto edge2 = c - a;
            const auto across = Vector3f::Cross(ray, edge2);
            const float determinant = Vector3f::Dot(edge1, across);
            if (determinant == 0.0f)
            {
                return;
            }

            const auto fromVertex = origin - a;
            const float u = Vector3f::Dot(fromVertex, across) / determinant;
            const auto offset = Vector3f::Cross(fromVertex, edge1);
            const float v = Vector3f::Dot(ray, offset) / determinant;
            const float distance = Vector3f::Dot(edge2, offset) / determinant;
            if (u >= 0.0f && v >= 0.0f && u + v <= 1.0f && distance >= 0.0f && distance < nearest)
            {
                nearest = distance;
            }
        }
        SharedPtr<Actor> TraceMeshes(Scene& scene, const SceneRay& ray, float& nearest)
        {
            SharedPtr<Actor> selected;
            scene.ForEachActor([&](Actor& actor)
            {
                if (!actor.IsActive())
                {
                    return;
                }

                const float previousNearest = nearest;
                const auto model = actor.GetTransform().GetMatrix();
                actor.ForEachComponent([&](const Component& component)
                {
                    const auto* meshComponent = dynamic_cast<const StaticMeshComponent*>(&component);
                    const auto mesh = meshComponent ? meshComponent->GetMesh() : SharedPtr<StaticMeshAsset>();
                    if (!mesh)
                    {
                        return;
                    }

                    const auto vertices = mesh->GetVertices();
                    const auto indices = mesh->GetIndices();
                    for (std::size_t index = 0; index < indices.size(); index += 3)
                    {
                        IntersectTriangle(ray.Origin, ray.Direction,
                            model.TransformPoint(vertices[indices[index]].Position),
                            model.TransformPoint(vertices[indices[index + 1]].Position),
                            model.TransformPoint(vertices[indices[index + 2]].Position), nearest);
                    }
                });
                if (nearest < previousNearest)
                {
                    selected = actor.AsRef();
                }
            });
            return selected;
        }
    }

    SharedPtr<Actor> PickSceneActor(Scene& scene, const RenderView& view, int32_t x, int32_t y)
    {
        float nearest = 1.0f;
        return TraceMeshes(scene, MakeSceneRay(view, x, y), nearest);
    }

    std::optional<Vector3f> FindScenePlacement(Scene& scene, const RenderView& view, int32_t x, int32_t y)
    {
        const auto ray = MakeSceneRay(view, x, y);
        float nearest = 1.0f;
        if (TraceMeshes(scene, ray, nearest))
        {
            return ray.Origin + ray.Direction * nearest;
        }
        if (ray.Direction[1] != 0.0f)
        {
            const float distance = -ray.Origin[1] / ray.Direction[1];
            if (distance >= 0.0f && distance <= 1.0f)
            {
                const auto position = ray.Origin + ray.Direction * distance;
                return Vector3f(position[0], 0.0f, position[2]);
            }
        }
        return std::nullopt;
    }
}
