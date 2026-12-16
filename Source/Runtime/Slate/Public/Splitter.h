#pragma once

#include "NativeGameApi.h"
#include "Panel.h"
#include <array>
#include <optional>
#include "Splitter.generated.h"

namespace libe
{
    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class SLATE_API Splitter final : public Panel
    {
        GENERATED_BODY()

    public:
        static constexpr float kHandleSize = 4;
        Splitter() noexcept;

        // Horizontal means side-by-side. The first child is on the left or top.
        LIBEFUNCTION(Property)
        bool IsHorizontal() const noexcept;
        LIBEFUNCTION(Property)
        void SetHorizontal(bool horizontal) noexcept;
        LIBEFUNCTION(Property)
        float GetRatio() const noexcept;
        LIBEFUNCTION(Property)
        void SetRatio(float ratio);
        LIBEFUNCTION()
        void SetMinimumSizes(float first, float second);

        std::array<float, 2> GetMinimumSizes() const noexcept;
        SlateRect GetHandleBounds() const noexcept;
        // The caller captures the pointer after a successful BeginDrag and routes
        // movement, release and capture loss until the drag ends.
        bool BeginDrag(float x, float y) noexcept;
        bool DragTo(float x, float y) noexcept;
        void EndDrag() noexcept;
        void CancelDrag() noexcept;

    protected:
        virtual void PaintOverlay(SlatePaintContext& context) const override;
        virtual SlateSize MeasureContent() noexcept override;
        virtual void ArrangeChildren(const SlateRect& bounds) noexcept override;
        virtual void OnChildrenChanged() noexcept override;

    private:
        struct Drag
        {
            SlateRect Bounds;
            float StartPosition;
            float StartLength;
            float StartRatio;
        };

        void ResetHandle() noexcept;
        std::optional<Drag> m_drag;
        SlateRect m_handleBounds;
        float m_ratio = 0.5f;
        float m_firstMinimum = 0;
        float m_secondMinimum = 0;
        bool m_horizontal = true;
    };
    LIBE_END_HOST_API
}
