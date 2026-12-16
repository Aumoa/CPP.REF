#pragma once

#include "NativeGameApi.h"
#include "LeafWidget.h"
#include "SliderBase.generated.h"

namespace libe
{
    // Shared track, input and drag behavior for the typed sliders.
    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class SLATE_API SliderBase : public LeafWidget
    {
        GENERATED_BODY()

    public:
        SliderBase() noexcept = default;

        LIBEFUNCTION(Property)
        bool IsEnabled() const noexcept;
        LIBEFUNCTION(Property)
        void SetEnabled(bool enabled) noexcept;
        // Explicit drag coordinates are in root output pixels.
        LIBEFUNCTION()
        bool BeginDrag(float x, float y);
        LIBEFUNCTION()
        bool DragTo(float x, float y);
        LIBEFUNCTION()
        void EndDrag() noexcept;
        // Restores the starting value and notifies the listener if it changed.
        LIBEFUNCTION()
        void CancelDrag();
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
        enum class ValueKind
        {
            Real,
            Integer,
        };

        explicit SliderBase(ValueKind valueKind) noexcept;
        double GetNumericValue() const noexcept;
        void SetNumericValue(double value);
        void SetNumericRange(double minimum, double maximum, double step);
        virtual void OnNumericValueChanged(double value);
        virtual SlateSize MeasureContent() noexcept override;

    private:
        double ToValuePrecision(double value) const noexcept;
        double ConstrainValue(double value) const noexcept;
        double GetAdjacentValue(bool increase) const noexcept;
        void UpdateValue(double value, bool notify);
        void UpdateFromPointer(float x, float y);

        double m_minimum = 0;
        double m_maximum = 1;
        double m_step = 0;
        double m_value = 0;
        double m_startValue = 0;
        ValueKind m_valueKind = ValueKind::Real;
        bool m_dragging = false;
        bool m_enabled = true;
    };
    LIBE_END_HOST_API
}
