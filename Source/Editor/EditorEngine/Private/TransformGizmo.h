#pragma once

#include "Actor.h"
#include "RenderView.h"
#include "SlatePaintContext.h"
#include "WeakPtr.h"
#include <array>
#include <optional>

namespace libe
{
    class SceneEdits;

    class TransformGizmo final
    {
    public:
        enum class Mode
        {
            Move,
            Rotate,
            Scale,
        };

        bool SetMode(Mode mode) noexcept;
        bool Update(const RenderView& view, const Transformf& transform, float dpiScale,
            std::optional<Vector2f> pointer);
        bool Hide() noexcept;
        bool BeginDrag(const SharedPtr<Actor>& actor, const Vector2f& pointer) noexcept;
        bool IsDragging() const noexcept;
        void DragTo(const Vector2f& pointer) noexcept;
        void CommitDrag(SceneEdits& history);
        void FinishDrag(bool cancel) noexcept;
        void Paint(SlatePaintContext& context) const;

    private:
        struct Axis
        {
            Vector3f World;
            Vector2f Screen;
            float ClipZ = 0.0f;
            float ClipW = 0.0f;
        };

        struct Projection
        {
            Vector2f Origin;
            Vector4f Clip;
            std::array<Axis, 3> Axes;
            std::array<Axis, 3> CameraAxes;
            float WorldRadius;
            float PixelRadius;
            float DpiScale;

            Vector2f Offset(const Axis& axis, float distance) const noexcept;
            Vector2f Offset(const Axis& a, const Axis& b, const Vector2f& distance) const noexcept;
            std::optional<Vector2f> SolvePlane(const Axis& a, const Axis& b, const Vector2f& offset) const noexcept;
        };

        static constexpr std::size_t kRingSegments = 48;

        struct Handle
        {
            enum class Shape
            {
                Arrow,
                Square,
                Plane,
                Ring,
                Center,
            };

            Shape Outline = Shape::Center;
            std::array<Vector2f, kRingSegments + 1> Points;
            std::size_t PointCount = 0;
            std::size_t AxisIndex = 0;
        };

        struct Hit
        {
            std::size_t Index;
            std::size_t Segment = 0;
        };

        struct Drag
        {
            WeakPtr<Actor> Target;
            Transformf Start;
            Vector2f Pointer;
            Projection StartProjection;
            Handle::Shape Shape;
            std::size_t AxisIndex;
            Vector2f RingTangent;
            std::optional<Matrix4x4f> WorldToParent;
            Quaternionf ParentRotationInverse;
        };

        void BuildHandles() noexcept;
        std::optional<Hit> HitTest(const Vector2f& pointer) const noexcept;
        void Move(const Drag& drag, const Vector2f& offset, Transformf& transform) const noexcept;
        void Rotate(const Drag& drag, const Vector2f& offset, Transformf& transform) const noexcept;
        void Scale(const Drag& drag, const Vector2f& offset, Transformf& transform) const noexcept;

        Mode m_mode = Mode::Move;
        RhiViewport m_viewport;
        Matrix4x4f m_viewProjection;
        Vector3f m_position;
        Quaternionf m_basisRotation;
        std::optional<Projection> m_projection;
        std::array<Handle, 7> m_handles;
        std::size_t m_handleCount = 0;
        std::optional<Drag> m_drag;
        std::optional<Vector2f> m_hoverPointer;
        std::optional<std::size_t> m_highlight;
    };
}
