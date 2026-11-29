#include "TranslationGizmo.h"
#include <algorithm>
#include <cmath>

namespace libe
{
    namespace
    {
        constexpr float kHandleLength = 68.0f;
        constexpr float kHeadLength = 13.0f;
        constexpr float kHeadHalfWidth = 6.0f;
        constexpr float kShaftHalfWidth = 1.5f;
        constexpr float kHitRadius = 6.0f;

        constexpr std::array<float, 4> kAxisColors[]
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

        constexpr std::array<float, 4> kHighlightColor
        {
            1.0f, 0.79f, 0.1f, 1.0f,
        };

        bool Contains(const RhiViewport& viewport, const Vector2f& point) noexcept
        {
            return point[0] >= viewport.X && point[0] < viewport.X + viewport.Width &&
                point[1] >= viewport.Y && point[1] < viewport.Y + viewport.Height;
        }

        void PaintHandle(std::vector<SlateColorRect>& draws, const RhiViewport& viewport,
            const Vector2f& origin, const Vector2f& direction, const std::array<float, 4>& color)
        {
            const auto tip = origin + direction * kHandleLength;
            const auto left = static_cast<int32_t>(std::max(static_cast<float>(viewport.X),
                std::floor(std::min(origin[0], tip[0]) - kHeadHalfWidth)));
            const auto right = static_cast<int32_t>(std::min(static_cast<float>(viewport.X + viewport.Width),
                std::ceil(std::max(origin[0], tip[0]) + kHeadHalfWidth)));
            const auto top = static_cast<int32_t>(std::max(static_cast<float>(viewport.Y),
                std::floor(std::min(origin[1], tip[1]) - kHeadHalfWidth)));
            const auto bottom = static_cast<int32_t>(std::min(static_cast<float>(viewport.Y + viewport.Height),
                std::ceil(std::max(origin[1], tip[1]) + kHeadHalfWidth)));
            const Vector2f across(-direction[1], direction[0]);

            // Rasterize the small arrow into spans for Slate's rectangle draw path.
            // Merge adjacent identical spans, including the usual horizontal and vertical shafts.
            const auto firstDraw = draws.size();
            for (int32_t y = top; y < bottom; ++y)
            {
                int32_t first = right;
                int32_t last = left - 1;
                const Vector2f rowOffset(left + 0.5f - origin[0], y + 0.5f - origin[1]);
                float along = Vector2f::Dot(rowOffset, direction);
                float side = Vector2f::Dot(rowOffset, across);
                for (int32_t x = left; x < right; ++x)
                {
                    const float halfWidth = along < kHandleLength - kHeadLength
                        ? kShaftHalfWidth : kHeadHalfWidth * (kHandleLength - along) / kHeadLength;
                    if (along >= 0.0f && std::abs(side) <= halfWidth)
                    {
                        first = std::min(first, x);
                        last = x;
                    }
                    along += direction[0];
                    side += across[0];
                }

                if (first > last)
                {
                    continue;
                }

                const auto x = static_cast<uint32_t>(first);
                const auto width = static_cast<uint32_t>(last - first + 1);
                if (draws.size() > firstDraw && draws.back().X == x && draws.back().Width == width &&
                    draws.back().Y + draws.back().Height == static_cast<uint32_t>(y))
                {
                    ++draws.back().Height;
                }
                else
                {
                    draws.push_back(
                    {
                        .X = x,
                        .Y = static_cast<uint32_t>(y),
                        .Width = width,
                        .Height = 1,
                        .Color = color,
                    });
                }
            }
        }
    }

    bool TranslationGizmo::Update(const RenderView& view, const Vector3f& position,
        std::optional<Vector2f> pointer) noexcept
    {
        m_viewport = view.GetViewport();
        const auto& matrix = view.GetViewProjectionMatrix();
        const auto clip = matrix[0] * position[0] + matrix[1] * position[1] + matrix[2] * position[2] + matrix[3];
        if (!(clip[3] > 0.0f && clip[2] >= 0.0f && clip[2] < clip[3]))
        {
            return Hide();
        }

        const Vector2f halfExtent(m_viewport.Width * 0.5f, m_viewport.Height * 0.5f);
        const Vector2f ndc(clip[0] / clip[3], clip[1] / clip[3]);
        const Vector2f origin(m_viewport.X + (ndc[0] + 1.0f) * halfExtent[0],
            m_viewport.Y + (1.0f - ndc[1]) * halfExtent[1]);
        if (!Contains(m_viewport, origin))
        {
            return Hide();
        }

        Projection projected
        {
            .Origin = origin,
            .Clip = clip,
            .Axes =
            {
            },
        };
        const float minimumScale = halfExtent[1] * view.GetProjectionMatrix()[1][1] / clip[3] * 0.08f;
        for (std::size_t index = 0; index < projected.Axes.size(); ++index)
        {
            const auto& axis = matrix[index];
            // Differentiate the screen position after the perspective divide along the world axis.
            const Vector2f derivative((axis[0] - ndc[0] * axis[3]) * halfExtent[0] / clip[3],
                -(axis[1] - ndc[1] * axis[3]) * halfExtent[1] / clip[3]);
            const float scale = std::sqrt(derivative.LengthSquared());
            if (scale > minimumScale && std::isfinite(scale))
            {
                projected.Axes[index] = AxisProjection
                {
                    .Direction = derivative / scale,
                    .PixelsPerUnit = scale,
                    .ClipZPerUnit = axis[2],
                    .ClipWPerUnit = axis[3],
                };
            }
        }

        bool changed = m_projection != projected;
        m_projection = projected;
        const auto highlight = m_drag ? std::optional(m_drag->Index) : (pointer ? HitTest(*pointer) : std::nullopt);
        changed |= m_highlight != highlight;
        m_highlight = highlight;
        return changed;
    }

    bool TranslationGizmo::Hide() noexcept
    {
        const bool wasVisible = m_projection.has_value();
        m_projection.reset();
        m_highlight.reset();
        return wasVisible;
    }

    std::optional<std::size_t> TranslationGizmo::HitTest(const Vector2f& pointer) const noexcept
    {
        if (!m_projection || !Contains(m_viewport, pointer))
        {
            return std::nullopt;
        }

        const auto offset = pointer - m_projection->Origin;
        float best = kHitRadius * kHitRadius;
        std::optional<std::size_t> hit;
        for (std::size_t index = 0; index < m_projection->Axes.size(); ++index)
        {
            const auto& axis = m_projection->Axes[index];
            if (axis.PixelsPerUnit == 0.0f)
            {
                continue;
            }

            const float along = Vector2f::Dot(offset, axis.Direction);
            if (along < kHitRadius || along > kHandleLength + kHitRadius)
            {
                continue;
            }

            const float distance = (offset - axis.Direction * std::min(along, kHandleLength)).LengthSquared();
            if (distance < best)
            {
                best = distance;
                hit = index;
            }
        }
        return hit;
    }

    bool TranslationGizmo::BeginDrag(const SharedPtr<Actor>& actor, const Vector2f& pointer) noexcept
    {
        const auto hit = HitTest(pointer);
        if (!hit)
        {
            return false;
        }

        m_drag = Drag
        {
            .Target = actor,
            .StartPosition = actor->GetTransform().Position,
            .StartPointer = pointer,
            .StartClip = m_projection->Clip,
            .Axis = m_projection->Axes[*hit],
            .Index = *hit,
        };
        return true;
    }

    bool TranslationGizmo::IsDragging() const noexcept
    {
        return m_drag.has_value();
    }

    void TranslationGizmo::DragTo(const Vector2f& pointer) noexcept
    {
        const auto& drag = *m_drag;
        const auto actor = drag.Target.Lock();
        if (!actor)
        {
            return;
        }

        const float travel = Vector2f::Dot(pointer - drag.StartPointer, drag.Axis.Direction);
        // Invert the perspective divide to keep the pivot under the projected pointer displacement.
        const float denominator = drag.Axis.PixelsPerUnit - travel * (drag.Axis.ClipWPerUnit / drag.StartClip[3]);
        if (!(denominator > drag.Axis.PixelsPerUnit * 0.001f))
        {
            return;
        }

        const float distance = travel / denominator;
        const float clipZ = drag.StartClip[2] + distance * drag.Axis.ClipZPerUnit;
        const float clipW = drag.StartClip[3] + distance * drag.Axis.ClipWPerUnit;
        const float position = drag.StartPosition[drag.Index] + distance;
        if (clipW > 0.0f && clipZ >= 0.0f && clipZ < clipW && std::isfinite(position))
        {
            actor->GetTransform().Position[drag.Index] = position;
        }
    }

    void TranslationGizmo::FinishDrag(bool cancel) noexcept
    {
        if (cancel && m_drag)
        {
            if (const auto actor = m_drag->Target.Lock())
            {
                actor->GetTransform().Position[m_drag->Index] = m_drag->StartPosition[m_drag->Index];
            }
        }
        m_drag.reset();
    }

    void TranslationGizmo::Paint(SlatePaintContext& context) const
    {
        if (!m_projection)
        {
            return;
        }

        std::vector<SlateColorRect> draws;
        for (std::size_t index = 0; index < m_projection->Axes.size(); ++index)
        {
            const auto& axis = m_projection->Axes[index];
            if (axis.PixelsPerUnit != 0.0f)
            {
                PaintHandle(draws, m_viewport, m_projection->Origin, axis.Direction,
                    m_highlight == index ? kHighlightColor : kAxisColors[index]);
            }
        }
        for (const auto& draw : draws)
        {
            context.AddRootRect(draw);
        }
    }
}
