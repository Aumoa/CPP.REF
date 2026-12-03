#pragma once

#include "LeafWidget.h"
#include "Slider.generated.h"

namespace libe
{
    // Horizontal normalized [0, 1] value. Hosts may map it to application units.
    LIBECLASS()
    class Slider : public LeafWidget
    {
        GENERATED_BODY()

    public:
        LIBEFUNCTION(Property)
        float GetValue() const noexcept;
        // Programmatic changes do not emit OnValueChanged.
        LIBEFUNCTION(Property)
        void SetValue(float value);
        LIBEFUNCTION(Property)
        bool IsEnabled() const noexcept;
        LIBEFUNCTION(Property)
        void SetEnabled(bool enabled) noexcept;
        LIBEFUNCTION()
        bool BeginDrag(float x, float y);
        LIBEFUNCTION()
        bool DragTo(float x, float y);
        LIBEFUNCTION()
        void EndDrag() noexcept;
        // Restores the initial value and emits OnValueChanged if it changes.
        LIBEFUNCTION()
        void CancelDrag();
        LIBEFUNCTION()
        virtual void OnValueChanged(float value);
        LIBEFUNCTION()
        virtual bool OnPointerButton(int button, float x, float y, bool isDown) override;
        LIBEFUNCTION()
        virtual bool OnPointerMove(float x, float y) override;
        LIBEFUNCTION()
        virtual bool OnKey(int key, bool isDown) override;
        LIBEFUNCTION()
        virtual void OnInputCanceled() override;
        virtual void Paint(SlatePaintContext& context) const override;

    protected:
        virtual SlateSize MeasureContent() noexcept override;

    private:
        void UpdateFromPointer(float x, float y);
        float m_value = 0;
        float m_startValue = 0;
        bool m_dragging = false;
        bool m_enabled = true;
    };
}
