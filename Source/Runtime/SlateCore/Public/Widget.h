#pragma once

#include "SharedRef.h"
#include "SlateLayout.h"
#include "SlateDrawData.h"
#include <vector>
#include "Widget.generated.h"

namespace libe
{
    class Panel;

    // Managed identity with shared ownership and one non-owning tree parent.
    LIBECLASS()
    class Widget : public Object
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

        // Measure the tree before arranging it, and measure again after content or tree changes.
        // Layout hooks must not mutate the tree. Bounds use root coordinates.
        SlateSize Measure() noexcept;
        void Arrange(const SlateRect& bounds) noexcept;
        SlateSize GetDesiredSize() const noexcept;
        SlateRect GetBounds() const noexcept;

        // Draw coordinates use the arranged root coordinate system.
        virtual void AppendDraws(std::vector<SlateColorRect>& draws) const;
        // Pointer coordinates are local to this widget. A handled press captures the pointer.
        LIBEFUNCTION()
        virtual bool OnPointerButton(int button, float x, float y, bool isDown);
        LIBEFUNCTION()
        virtual bool OnPointerMove(float x, float y);
        LIBEFUNCTION()
        virtual bool OnKey(int key, bool isDown);
        LIBEFUNCTION()
        virtual bool OnText(int codePoint);
        LIBEFUNCTION()
        virtual void OnInputCanceled();

    protected:
        virtual SlateSize MeasureContent() noexcept;
        virtual void ArrangeChildren(const SlateRect& bounds) noexcept;

    private:
        friend class Panel;
        virtual void OnDestroy() noexcept final;
        // Infrastructure hook. Panels seal subtree cleanup; user lifecycle hooks are separate.
        virtual void DestroyChildren() noexcept;
        Panel* m_parent = nullptr;
        SlateSize m_desiredSize;
        SlateRect m_bounds;
    };
}
