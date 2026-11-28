#pragma once

#include "Actor.h"
#include "RenderView.h"
#include "SlateDrawData.h"
#include "WeakPtr.h"
#include <array>
#include <optional>
#include <vector>

namespace libe
{
    class TranslationGizmo final
    {
    public:
        bool Update(const RenderView& view, const Vector3f& position, std::optional<Vector2f> pointer) noexcept;
        bool Hide() noexcept;
        bool BeginDrag(const SharedPtr<Actor>& actor, const Vector2f& pointer) noexcept;
        bool IsDragging() const noexcept;
        void DragTo(const Vector2f& pointer) noexcept;
        void FinishDrag(bool cancel) noexcept;
        void Paint(std::vector<SlateColorRect>& draws) const;

    private:
        struct AxisProjection
        {
            Vector2f Direction;
            float PixelsPerUnit = 0.0f;
            float ClipZPerUnit = 0.0f;
            float ClipWPerUnit = 0.0f;
            bool operator==(const AxisProjection&) const noexcept = default;
        };

        struct Projection
        {
            Vector2f Origin;
            Vector4f Clip;
            std::array<AxisProjection, 3> Axes;
            bool operator==(const Projection&) const noexcept = default;
        };

        struct Drag
        {
            WeakPtr<Actor> Target;
            Vector3f StartPosition;
            Vector2f StartPointer;
            Vector4f StartClip;
            AxisProjection Axis;
            std::size_t Index;
        };

        std::optional<std::size_t> HitTest(const Vector2f& pointer) const noexcept;

        RhiViewport m_viewport;
        std::optional<Projection> m_projection;
        std::optional<Drag> m_drag;
        std::optional<std::size_t> m_highlight;
    };
}
