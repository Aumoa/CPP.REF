#pragma once

#include "NativeGameApi.h"
#include "SharedRef.h"
#include "SlateGeometry.h"
#include "SlatePaintContext.h"

#include "Widget.generated.h"

namespace libe
{
    class Panel;

    // Managed identity with shared ownership and one non-owning tree parent.
#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#pragma warning(push)
#pragma warning(disable: 4251 4275)
#endif
    LIBECLASS()
    class LIBE_GAME_API Widget : public Object
    {
        GENERATED_BODY()

    public:
        Widget() noexcept = default;
        virtual ~Widget() noexcept override = default;
        Widget(const Widget&) = delete;
        Widget& operator=(const Widget&) = delete;
        Widget(Widget&&) = delete;
        Widget& operator=(Widget&&) = delete;

        Panel* GetParent() noexcept;
        const Panel* GetParent() const noexcept;

        enum class LayoutInvalidation
        {
            Measure,
            Arrange,
        };

        // Setters invalidate layout; Arrange also refreshes pending measurement.
        void InvalidateLayout(LayoutInvalidation reason = LayoutInvalidation::Measure) noexcept;

        // Measure the tree before arranging it, and measure again after content or tree changes.
        // Layout hooks must not mutate the tree. Bounds use root coordinates.
        SlateSize Measure() noexcept;
        void Arrange(const SlateRect& bounds) noexcept;
        // Root entry point. Descendants inherit this output transform and clip.
        void ArrangeGeometry(const SlateGeometry& geometry, SlatePoint layoutOrigin = {}) noexcept;
        const SlateGeometry& GetGeometry() const noexcept;
        virtual void Paint(SlatePaintContext& context) const;
        // Changes to custom drawing inputs must invalidate this widget.
        LIBEFUNCTION()
        void InvalidatePaint() const noexcept;
        bool HasPendingPaint() const noexcept;
        // Updates only dirty cache branches, then appends retained draws in tree order.
        void PaintTree(SlatePaintContext& context) const;
        bool ContainsRect(const SlateRect& layoutRect, float x, float y) const noexcept;
        SlatePoint RootToLayout(SlatePoint point) const noexcept;
        bool ContainsPoint(float x, float y) const noexcept;
        bool HasPendingLayout() const noexcept;
        SlateSize GetDesiredSize() const noexcept;
        SlateRect GetBounds() const noexcept;

        // Draw coordinates use the arranged root coordinate system.
        virtual void AppendDraws(std::vector<SlateColorRect>& draws) const;
        // Pointer coordinates are logical units local to this widget. A handled press captures the pointer.
        LIBEFUNCTION()
        virtual bool OnPointerButton(int button, float x, float y, bool isDown);
        LIBEFUNCTION()
        virtual bool OnPointerMove(float x, float y);
        // Returns true when the widget consumes the wheel event.
        LIBEFUNCTION()
        virtual bool OnPointerWheel(float x, float y, float horizontal, float vertical, bool isPrecise);
        LIBEFUNCTION()
        virtual bool OnKey(int key, bool isDown);
        LIBEFUNCTION()
        virtual bool OnText(int codePoint);
        LIBEFUNCTION()
        virtual void OnInputCanceled();

        // Routes an output-pixel position through the clipped subtree, front to back and children first.
        static bool RoutePointerWheel(const SharedRef<Widget>& root, SlatePoint position,
            float horizontal, float vertical, bool isPrecise);

    protected:
        virtual void PaintOverlay(SlatePaintContext& context) const;
        virtual SlateSize MeasureContent() noexcept;
        virtual void ArrangeChildren(const SlateRect& bounds) noexcept;

    private:
        friend class Panel;
        virtual void OnDestroy() noexcept final;
        // Infrastructure hook. Panels seal subtree cleanup; user lifecycle hooks are separate.
        virtual void DestroyChildren() noexcept;
        void ArrangeInternal(const SlateRect& bounds, const SlateGeometry& geometry) noexcept;
        void UpdatePaintCache(const SlatePaintContext& context) const;
        void AppendPaintCache(SlatePaintContext& context) const;
        mutable std::vector<SlateColorRect> m_paintCache;
        mutable std::vector<SlateColorRect> m_overlayCache;
        mutable SlatePaintContext::State m_paintState;
        mutable bool m_paintDirty = true;
        mutable bool m_subtreePaintDirty = true;
        SlateGeometry m_geometry;
        Panel* m_parent = nullptr;
        SlateSize m_desiredSize;
        SlateRect m_bounds;
        bool m_hasRootGeometry = false;
        bool m_measureDirty = true;
        bool m_arrangeDirty = true;
    };
#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#pragma warning(pop)
#endif
}
