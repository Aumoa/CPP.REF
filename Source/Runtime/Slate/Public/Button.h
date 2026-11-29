#pragma once

#include "Border.h"
#include "Button.generated.h"

namespace libe
{
    LIBECLASS()
    class Button : public Border
    {
        GENERATED_BODY()

    public:
        Button();
        LIBEFUNCTION(Property)
        bool IsEnabled() const noexcept;
        LIBEFUNCTION(Property)
        void SetEnabled(bool enabled) noexcept;
        LIBEFUNCTION(Property)
        bool IsPressed() const noexcept;
        // Output-pixel input. Capture after BeginPress succeeds; forward move,
        // release outside bounds, and CancelPress on capture/focus/geometry loss.
        LIBEFUNCTION()
        bool BeginPress(float x, float y) noexcept;
        LIBEFUNCTION()
        void MovePointer(float x, float y) noexcept;
        LIBEFUNCTION()
        bool EndPress(float x, float y);
        LIBEFUNCTION()
        void CancelPress() noexcept;
        // Keyboard/accessibility activation uses the same enabled/click contract.
        LIBEFUNCTION()
        bool Activate();
        LIBEFUNCTION()
        virtual void OnClicked();
        virtual void Paint(SlatePaintContext& context) const override;

    protected:
        virtual SlateSize MeasureContent() noexcept override;

    private:
        bool m_enabled = true;
        bool m_hovered = false;
        bool m_pressed = false;
    };
}
