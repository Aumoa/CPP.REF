#include "TransformGizmo.h"
#include "SceneEdits.h"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <span>

namespace libe
{
    namespace
    {
        constexpr float kRadius = 68.0f;
        constexpr float kHitRadius = 5.0f;
        constexpr float kTurn = 2.0f * std::numbers::pi_v<float>;

        using HandleColor = std::array<float, 4>;
        constexpr HandleColor kAxisColors[]
        {
            {
                1.0f, 0.055f, 0.075f, 1.0f,
            },
            {
                0.12f, 0.95f, 0.14f, 1.0f,
            },
            {
                0.07f, 0.35f, 1.0f, 1.0f,
            },
        };
        constexpr HandleColor kNeutralColor
        {
            0.76f, 0.76f, 0.76f, 1.0f,
        };
        constexpr HandleColor kHighlightColor
        {
            1.0f, 0.79f, 0.1f, 1.0f,
        };

        float Cross(const Vector2f& a, const Vector2f& b) noexcept
        {
            return a[0] * b[1] - a[1] * b[0];
        }

        bool Contains(const RhiViewport& viewport, const Vector2f& point) noexcept
        {
            return point[0] >= viewport.X && point[0] < viewport.X + viewport.Width &&
                point[1] >= viewport.Y && point[1] < viewport.Y + viewport.Height;
        }

        bool IsInside(std::span<const Vector2f> polygon, const Vector2f& point) noexcept
        {
            bool positive = false;
            bool negative = false;
            auto previous = polygon.back();
            for (const auto& next : polygon)
            {
                const float side = Cross(next - previous, point - previous);
                positive |= side > 0.0f;
                negative |= side < 0.0f;
                previous = next;
            }
            return positive != negative;
        }

        float DistanceSquaredToSegment(const Vector2f& point, const Vector2f& a, const Vector2f& b) noexcept
        {
            const auto line = b - a;
            const auto lengthSquared = line.LengthSquared();
            const auto offset = point - a;
            const auto t = lengthSquared > 0.0f ? std::clamp(Vector2f::Dot(offset, line) / lengthSquared, 0.0f, 1.0f) : 0.0f;
            return (offset - line * t).LengthSquared();
        }

        void PaintPolygon(SlatePaintContext& context, const RhiViewport& viewport,
            std::span<const Vector2f> points, const HandleColor& color)
        {
            auto [first, last] = std::ranges::minmax_element(points, {}, [](const Vector2f& point)
            {
                return point[1];
            });
            const auto top = static_cast<int32_t>(std::max(static_cast<float>(viewport.Y), std::ceil((*first)[1] - 0.5f)));
            const auto bottom = static_cast<int32_t>(std::min(static_cast<float>(viewport.Y + viewport.Height),
                std::ceil((*last)[1] - 0.5f)));

            SlateColorRect pending
            {
            };
            for (int32_t y = top; y < bottom; ++y)
            {
                const float scan = y + 0.5f;
                float left = static_cast<float>(viewport.X + viewport.Width);
                float right = static_cast<float>(viewport.X);
                auto a = points.back();
                for (const auto& b : points)
                {
                    if ((a[1] <= scan) != (b[1] <= scan))
                    {
                        const float x = a[0] + (b[0] - a[0]) * ((scan - a[1]) / (b[1] - a[1]));
                        left = std::min(left, x);
                        right = std::max(right, x);
                    }
                    a = b;
                }

                const auto x = static_cast<int32_t>(std::max(static_cast<float>(viewport.X), std::ceil(left - 0.5f)));
                const auto end = static_cast<int32_t>(std::min(static_cast<float>(viewport.X + viewport.Width),
                    std::ceil(right - 0.5f)));
                const auto width = static_cast<uint32_t>(std::max(end - x, 0));
                if (width && pending.Height && pending.X == static_cast<uint32_t>(x) && pending.Width == width &&
                    pending.Y + pending.Height == static_cast<uint32_t>(y))
                {
                    ++pending.Height;
                    continue;
                }
                if (pending.Height)
                {
                    context.AddRootRect(pending);
                }
                pending = SlateColorRect
                {
                    .X = static_cast<uint32_t>(x),
                    .Y = static_cast<uint32_t>(y),
                    .Width = width,
                    .Height = width ? 1u : 0u,
                    .Color = color,
                };
            }
            if (pending.Height)
            {
                context.AddRootRect(pending);
            }
        }

        void PaintLine(SlatePaintContext& context, const RhiViewport& viewport, const Vector2f& a,
            const Vector2f& b, float halfWidth, const HandleColor& color)
        {
            const auto direction = b - a;
            const auto length = direction.Length();
            if (length < 0.01f)
            {
                return;
            }

            const auto along = direction * (halfWidth / length);
            const Vector2f side(-along[1], along[0]);
            const std::array corners
            {
                a - along - side, b + along - side, b + along + side, a - along + side,
            };
            PaintPolygon(context, viewport, corners, color);
        }

        void PaintSquare(SlatePaintContext& context, const RhiViewport& viewport, const Vector2f& center,
            float halfWidth, const HandleColor& color)
        {
            const std::array corners
            {
                center + Vector2f(-halfWidth, -halfWidth), center + Vector2f(halfWidth, -halfWidth),
                center + Vector2f(halfWidth, halfWidth), center + Vector2f(-halfWidth, halfWidth),
            };
            PaintPolygon(context, viewport, corners, color);
        }
    }

    Vector2f TransformGizmo::Projection::Offset(const Axis& axis, float distance) const noexcept
    {
        return axis.Screen * (distance / (1.0f + axis.ClipW * distance / Clip[3]));
    }

    Vector2f TransformGizmo::Projection::Offset(const Axis& a, const Axis& b, const Vector2f& distance) const noexcept
    {
        const auto w = a.ClipW * distance[0] + b.ClipW * distance[1];
        return (a.Screen * distance[0] + b.Screen * distance[1]) / (1.0f + w / Clip[3]);
    }

    std::optional<Vector2f> TransformGizmo::Projection::SolvePlane(const Axis& a, const Axis& b,
        const Vector2f& offset) const noexcept
    {
        // Move the perspective denominator to the other side, then solve the two screen equations.
        const auto x = a.Screen - offset * (a.ClipW / Clip[3]);
        const auto y = b.Screen - offset * (b.ClipW / Clip[3]);
        const float determinant = Cross(x, y);
        if (!(std::abs(determinant) > 0.002f * PixelRadius * PixelRadius / (WorldRadius * WorldRadius)))
        {
            return std::nullopt;
        }
        return Vector2f(Cross(offset, y), Cross(x, offset)) / determinant;
    }

    bool TransformGizmo::SetMode(Mode mode) noexcept
    {
        if (m_mode == mode)
        {
            return false;
        }
        m_mode = mode;
        m_projection.reset();
        m_hoverPointer.reset();
        m_highlight.reset();
        return true;
    }

    bool TransformGizmo::Update(const RenderView& view, const Transformf& transform, float dpiScale,
        std::optional<Vector2f> pointer)
    {
        const auto& matrix = view.GetViewProjectionMatrix();
        const auto& viewport = view.GetViewport();
        const auto basis = m_mode == Mode::Scale ? transform.Rotation : Quaternionf::Identity();
        bool changed = !m_projection || viewport.X != m_viewport.X || viewport.Y != m_viewport.Y ||
            viewport.Width != m_viewport.Width || viewport.Height != m_viewport.Height || matrix != m_viewProjection ||
            transform.Position != m_position || basis != m_basisRotation || m_projection->DpiScale != dpiScale;
        if (changed)
        {
            m_viewport = viewport;
            m_viewProjection = matrix;
            m_position = transform.Position;
            m_basisRotation = basis;
            const auto& position = transform.Position;
            const auto clip = matrix.TransformVector(Vector4f(position[0], position[1], position[2], 1.0f));
            if (!(clip[3] > 0.0f && clip[2] >= 0.0f && clip[2] < clip[3]))
            {
                return Hide();
            }

            const Vector2f halfExtent(viewport.Width * 0.5f, viewport.Height * 0.5f);
            const Vector2f ndc(clip[0] / clip[3], clip[1] / clip[3]);
            const Vector2f origin(viewport.X + (ndc[0] + 1.0f) * halfExtent[0],
                viewport.Y + (1.0f - ndc[1]) * halfExtent[1]);
            if (!Contains(viewport, origin))
            {
                return Hide();
            }

            // Limit the world-space radius near the camera (or in a very small viewport).
            const auto pixelsPerUnit = halfExtent[1] * view.GetProjectionMatrix()[1][1] / clip[3];
            const auto radius = std::min(kRadius * dpiScale / pixelsPerUnit, clip[3] * 0.32f);
            m_projection = Projection
            {
                .Origin = origin,
                .Clip = clip,
                .Axes = {},
                .CameraAxes = {},
                .WorldRadius = radius,
                .PixelRadius = radius * pixelsPerUnit,
                .DpiScale = dpiScale,
            };

            const auto projectAxis = [&](const Vector3f& world)
            {
                const auto axis = matrix.TransformVector(Vector4f(world[0], world[1], world[2], 0.0f));
                return Axis
                {
                    .World = world,
                    .Screen = Vector2f((axis[0] - ndc[0] * axis[3]) * halfExtent[0],
                        -(axis[1] - ndc[1] * axis[3]) * halfExtent[1]) / clip[3],
                    .ClipZ = axis[2],
                    .ClipW = axis[3],
                };
            };

            const auto& camera = view.GetViewMatrix();
            for (std::size_t i = 0; i < 3; ++i)
            {
                Vector3f axis;
                axis[i] = 1.0f;
                m_projection->Axes[i] = projectAxis(basis == Quaternionf::Identity() ? axis : basis.RotateVector(axis));
                m_projection->CameraAxes[i] = projectAxis(Vector3f(camera[0][i], camera[1][i], camera[2][i]));
            }
            BuildHandles();
        }

        if (m_drag || (!changed && pointer == m_hoverPointer))
        {
            return changed;
        }
        m_hoverPointer = pointer;
        const auto hit = pointer ? HitTest(*pointer) : std::nullopt;
        const auto highlight = hit ? std::optional(hit->Index) : std::nullopt;
        changed |= m_highlight != highlight;
        m_highlight = highlight;
        return changed;
    }

    void TransformGizmo::BuildHandles() noexcept
    {
        const auto& projection = *m_projection;
        const auto radius = projection.WorldRadius;
        m_handleCount = 0;

        if (m_mode == Mode::Rotate)
        {
            for (std::size_t i = 0; i < 4; ++i)
            {
                auto& handle = m_handles[m_handleCount++];
                handle.Outline = Handle::Shape::Ring;
                handle.AxisIndex = i;
                const bool isScreen = i == 3;
                const auto& a = isScreen ? projection.CameraAxes[0] : projection.Axes[(i + 1) % 3];
                const auto& b = isScreen ? projection.CameraAxes[1] : projection.Axes[(i + 2) % 3];
                const auto ringRadius = isScreen ? radius * 1.2f : radius;
                const auto center = projection.Origin;
                handle.PointCount = kRingSegments + 1;
                for (std::size_t segment = 0; segment < kRingSegments; ++segment)
                {
                    const auto angle = kTurn * static_cast<float>(segment) / kRingSegments;
                    handle.Points[segment] = center +
                        projection.Offset(a, b, Vector2f(std::cos(angle), std::sin(angle)) * ringRadius);
                }
                handle.Points[kRingSegments] = handle.Points[0];
            }
        }
        else
        {
            for (std::size_t i = 0; i < 3; ++i)
            {
                const auto tip = projection.Offset(projection.Axes[i], radius);
                if (tip.LengthSquared() < 14.0f * 14.0f * projection.DpiScale * projection.DpiScale)
                {
                    continue;
                }
                auto& handle = m_handles[m_handleCount++];
                handle.Outline = m_mode == Mode::Move ? Handle::Shape::Arrow : Handle::Shape::Square;
                handle.AxisIndex = i;
                handle.PointCount = 2;
                handle.Points[0] = projection.Origin;
                handle.Points[1] = projection.Origin + tip;
            }
            for (std::size_t i = 0; i < 3; ++i)
            {
                const auto& a = projection.Axes[(i + 1) % 3];
                const auto& b = projection.Axes[(i + 2) % 3];
                constexpr float kNear = 0.21f;
                constexpr float kFar = 0.45f;
                const auto corner = projection.Offset(a, b, Vector2f(kNear, kNear) * radius);
                const auto alongA = projection.Offset(a, b, Vector2f(kFar, kNear) * radius);
                const auto alongB = projection.Offset(a, b, Vector2f(kNear, kFar) * radius);
                const auto edgeA = alongA - corner;
                const auto edgeB = alongB - corner;
                const auto area = std::abs(Cross(edgeA, edgeB));
                if (!(area > 5.0f * projection.DpiScale * std::max(edgeA.Length(), edgeB.Length())))
                {
                    continue;
                }

                auto& handle = m_handles[m_handleCount++];
                handle.Outline = Handle::Shape::Plane;
                handle.AxisIndex = i;
                handle.PointCount = 4;
                handle.Points[0] = projection.Origin + corner;
                handle.Points[1] = projection.Origin + alongA;
                handle.Points[2] = projection.Origin + projection.Offset(a, b, Vector2f(kFar, kFar) * radius);
                handle.Points[3] = projection.Origin + alongB;
            }
        }

        auto& center = m_handles[m_handleCount++];
        center.Outline = Handle::Shape::Center;
        center.AxisIndex = 3;
        center.PointCount = 1;
        center.Points[0] = projection.Origin;
    }

    bool TransformGizmo::Hide() noexcept
    {
        const bool wasVisible = m_projection.has_value();
        m_projection.reset();
        m_hoverPointer.reset();
        m_highlight.reset();
        return wasVisible;
    }

    std::optional<TransformGizmo::Hit> TransformGizmo::HitTest(const Vector2f& pointer) const noexcept
    {
        if (!m_projection || !Contains(m_viewport, pointer))
        {
            return std::nullopt;
        }

        const auto& projection = *m_projection;
        const auto relative = pointer - projection.Origin;
        const float hitRadius = kHitRadius * projection.DpiScale;
        if (std::max(std::abs(relative[0]), std::abs(relative[1])) <= hitRadius)
        {
            return Hit(m_handleCount - 1);
        }

        float best = hitRadius * hitRadius;
        std::optional<Hit> hit;
        for (std::size_t i = 0; i + 1 < m_handleCount; ++i)
        {
            const auto& handle = m_handles[i];
            if (handle.Outline == Handle::Shape::Plane)
            {
                if (IsInside(std::span(handle.Points).first(handle.PointCount), pointer))
                {
                    return Hit(i);
                }
                continue;
            }

            for (std::size_t segment = 0; segment + 1 < handle.PointCount; ++segment)
            {
                const auto distance = DistanceSquaredToSegment(pointer, handle.Points[segment], handle.Points[segment + 1]);
                if (distance < best)
                {
                    best = distance;
                    hit = Hit(i, segment);
                }
            }
        }
        if (!hit && m_mode == Mode::Rotate && relative.LengthSquared() < projection.PixelRadius * projection.PixelRadius)
        {
            return Hit(m_handleCount - 1);
        }
        return hit;
    }

    bool TransformGizmo::BeginDrag(const SharedPtr<Actor>& actor, const Vector2f& pointer) noexcept
    {
        const auto hit = HitTest(pointer);
        if (!hit)
        {
            return false;
        }

        const auto& handle = m_handles[hit->Index];
        const auto tangent = handle.Outline == Handle::Shape::Ring
            ? (handle.Points[hit->Segment + 1] - handle.Points[hit->Segment]) * (kRingSegments / kTurn)
            : Vector2f();
        std::optional<Matrix4x4f> worldToParent;
        Quaternionf parentRotationInverse;
        if (const auto parent = actor->GetParent())
        {
            try
            {
                if (m_mode == Mode::Move)
                {
                    worldToParent = parent->GetWorldMatrix().Inverse();
                }
                else if (m_mode == Mode::Rotate)
                {
                    parentRotationInverse = parent->GetWorldRotation().Conjugate();
                }
            }
            catch (const std::domain_error&)
            {
                return false;
            }
        }
        m_drag = Drag
        {
            .Target = actor,
            .Start = actor->GetTransform(),
            .Pointer = pointer,
            .StartProjection = *m_projection,
            .Shape = handle.Outline,
            .AxisIndex = handle.AxisIndex,
            .RingTangent = tangent,
            .WorldToParent = worldToParent,
            .ParentRotationInverse = parentRotationInverse,
        };
        return true;
    }

    bool TransformGizmo::IsDragging() const noexcept
    {
        return m_drag.has_value();
    }

    void TransformGizmo::Move(const Drag& drag, const Vector2f& offset, Transformf& transform) const noexcept
    {
        const auto& projection = drag.StartProjection;
        const auto index = drag.AxisIndex;
        Vector3f delta;
        float z = projection.Clip[2];
        float w = projection.Clip[3];
        if (drag.Shape == Handle::Shape::Arrow)
        {
            const auto& a = projection.Axes[index];
            const auto pixelsPerUnit = a.Screen.Length();
            const auto traveled = Vector2f::Dot(offset, a.Screen) / pixelsPerUnit;
            const auto denominator = pixelsPerUnit - traveled * (a.ClipW / w);
            if (!(denominator > pixelsPerUnit * 0.001f))
            {
                return;
            }
            const auto distance = traveled / denominator;
            delta = a.World * distance;
            z += a.ClipZ * distance;
            w += a.ClipW * distance;
        }
        else
        {
            const bool free = drag.Shape == Handle::Shape::Center;
            const auto& a = free ? projection.CameraAxes[0] : projection.Axes[(index + 1) % 3];
            const auto& b = free ? projection.CameraAxes[1] : projection.Axes[(index + 2) % 3];
            const auto anchor = drag.Pointer - projection.Origin;
            const auto start = projection.SolvePlane(a, b, anchor);
            const auto end = projection.SolvePlane(a, b, anchor + offset);
            if (!start || !end)
            {
                return;
            }
            const auto distance = *end - *start;
            delta = a.World * distance[0] + b.World * distance[1];
            z += a.ClipZ * distance[0] + b.ClipZ * distance[1];
            w += a.ClipW * distance[0] + b.ClipW * distance[1];
        }
        const auto position = drag.Start.Position + (drag.WorldToParent ? drag.WorldToParent->TransformDirection(delta) : delta);
        if (w > 0.0f && z >= 0.0f && z < w && std::isfinite(position.LengthSquared()))
        {
            transform.Position = position;
        }
    }

    void TransformGizmo::Rotate(const Drag& drag, const Vector2f& offset, Transformf& transform) const noexcept
    {
        const auto& projection = drag.StartProjection;
        Vector3f axis;
        float angle = 0.0f;
        if (drag.Shape == Handle::Shape::Center)
        {
            const auto trackball = [&](const Vector2f& point)
            {
                const auto local = (point - projection.Origin) / projection.PixelRadius;
                const auto lengthSquared = local.LengthSquared();
                const auto xy = local / std::max(1.0f, std::sqrt(lengthSquared));
                return projection.CameraAxes[0].World * xy[0] - projection.CameraAxes[1].World * xy[1] +
                    projection.CameraAxes[2].World * std::sqrt(std::max(1.0f - lengthSquared, 0.0f));
            };
            const auto start = trackball(drag.Pointer);
            const auto end = trackball(drag.Pointer + offset);
            axis = Vector3f::Cross(start, end);
            angle = std::atan2(axis.Length(), Vector3f::Dot(start, end));
        }
        else
        {
            const auto i = drag.AxisIndex;
            const auto& a = i == 3 ? projection.CameraAxes[0] : projection.Axes[(i + 1) % 3];
            const auto& b = i == 3 ? projection.CameraAxes[1] : projection.Axes[(i + 2) % 3];
            axis = i == 3 ? projection.CameraAxes[2].World : projection.Axes[i].World;

            const auto initial = drag.Pointer - projection.Origin;
            const auto planarArea = std::abs(Cross(a.Screen, b.Screen)) * projection.WorldRadius * projection.WorldRadius;
            if (planarArea > 0.25f * projection.PixelRadius * projection.PixelRadius)
            {
                const auto start = projection.SolvePlane(a, b, initial);
                const auto end = projection.SolvePlane(a, b, initial + offset);
                if (start && end && end->LengthSquared() > 1e-8f)
                {
                    angle = std::atan2(Cross(*start, *end), Vector2f::Dot(*start, *end));
                }
                else
                {
                    return;
                }
            }
            else
            {
                // An edge-on ring has no usable plane inverse. Follow the picked arc's screen tangent.
                const auto tangent = drag.RingTangent;
                angle = Vector2f::Dot(offset, tangent) / std::max(tangent.LengthSquared(),
                    0.04f * projection.PixelRadius * projection.PixelRadius);
            }
        }
        if (std::isfinite(angle))
        {
            transform.Rotation = axis.LengthSquared() > 1e-10f
                ? Quaternionf::FromAxisAngle(drag.ParentRotationInverse.RotateVector(axis), angle) * drag.Start.Rotation
                : drag.Start.Rotation;
        }
    }

    void TransformGizmo::Scale(const Drag& drag, const Vector2f& offset, Transformf& transform) const noexcept
    {
        const auto& projection = drag.StartProjection;
        const auto index = drag.AxisIndex;
        auto scale = drag.Start.Scale;
        const auto apply = [&](std::size_t axis, float change)
        {
            const auto original = drag.Start.Scale[axis];
            scale[axis] = original == 0.0f ? change : original * (1.0f + change);
        };

        if (drag.Shape == Handle::Shape::Center)
        {
            const auto change = (offset[0] - offset[1]) / (projection.PixelRadius * std::numbers::sqrt2_v<float>);
            for (std::size_t i = 0; i < 3; ++i)
            {
                apply(i, change);
            }
        }
        else if (drag.Shape == Handle::Shape::Plane)
        {
            const auto a = (index + 1) % 3;
            const auto b = (index + 2) % 3;
            const auto x = projection.Offset(projection.Axes[a], projection.WorldRadius);
            const auto y = projection.Offset(projection.Axes[b], projection.WorldRadius);
            const auto determinant = Cross(x, y);
            apply(a, Cross(offset, y) / determinant);
            apply(b, Cross(x, offset) / determinant);
        }
        else
        {
            const auto axis = projection.Offset(projection.Axes[index], projection.WorldRadius);
            apply(index, Vector2f::Dot(offset, axis) / axis.LengthSquared());
        }

        if (std::isfinite(scale.LengthSquared()))
        {
            transform.Scale = scale;
        }
    }

    void TransformGizmo::DragTo(const Vector2f& pointer) noexcept
    {
        const auto& drag = *m_drag;
        if (const auto actor = drag.Target.Lock())
        {
            const auto offset = pointer - drag.Pointer;
            auto& transform = actor->GetTransform();
            switch (m_mode)
            {
            case Mode::Move:
                Move(drag, offset, transform);
                break;
            case Mode::Rotate:
                Rotate(drag, offset, transform);
                break;
            case Mode::Scale:
                Scale(drag, offset, transform);
                break;
            }
        }
    }

    void TransformGizmo::CommitDrag(SceneEdits& history)
    {
        check(m_drag.has_value());
        if (const auto actor = m_drag->Target.Lock())
        {
            history.RecordTransform(m_drag->Target, m_drag->Start, actor->GetTransform());
        }
        FinishDrag(false);
    }

    void TransformGizmo::FinishDrag(bool cancel) noexcept
    {
        if (cancel && m_drag)
        {
            if (const auto actor = m_drag->Target.Lock())
            {
                actor->GetTransform() = m_drag->Start;
            }
        }
        m_drag.reset();
    }

    void TransformGizmo::Paint(SlatePaintContext& context) const
    {
        if (!m_projection)
        {
            return;
        }

        const auto dpi = m_projection->DpiScale;
        for (std::size_t i = 0; i < m_handleCount; ++i)
        {
            const auto& handle = m_handles[i];
            const bool highlighted = m_drag ? m_drag->Shape == handle.Outline && m_drag->AxisIndex == handle.AxisIndex
                                            : m_highlight == i;
            const auto color = highlighted ? kHighlightColor :
                (handle.AxisIndex == 3 ? kNeutralColor : kAxisColors[handle.AxisIndex]);
            switch (handle.Outline)
            {
            case Handle::Shape::Plane:
            {
                auto fill = color;
                fill[3] = 0.65f;
                PaintPolygon(context, m_viewport, std::span(handle.Points).first(handle.PointCount), fill);
                break;
            }
            case Handle::Shape::Ring:
                for (std::size_t j = 0; j + 1 < handle.PointCount; ++j)
                {
                    PaintLine(context, m_viewport, handle.Points[j], handle.Points[j + 1], dpi, color);
                }
                break;
            case Handle::Shape::Arrow:
            {
                const auto origin = handle.Points[0];
                const auto tip = handle.Points[1];
                const auto direction = (tip - origin) / (tip - origin).Length();
                const Vector2f side(-direction[1], direction[0]);
                const auto base = tip - direction * (12.0f * dpi);
                const std::array corners
                {
                    tip, base + side * (5.0f * dpi), base - side * (5.0f * dpi),
                };
                PaintLine(context, m_viewport, origin, base, 1.25f * dpi, color);
                PaintPolygon(context, m_viewport, corners, color);
                break;
            }
            case Handle::Shape::Square:
                PaintLine(context, m_viewport, handle.Points[0], handle.Points[1], 1.25f * dpi, color);
                PaintSquare(context, m_viewport, handle.Points[1], 4.75f * dpi, color);
                break;
            case Handle::Shape::Center:
                PaintSquare(context, m_viewport, handle.Points[0], (m_mode == Mode::Rotate ? 3.0f : 5.0f) * dpi, color);
                break;
            }
        }
    }
}
