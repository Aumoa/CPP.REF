#pragma once

#include "Button.h"
#include "CheckBox.generated.h"

namespace libe
{
    // Optional content is a label; the square indicator is drawn independently.
    LIBECLASS()
    class CheckBox : public Button
    {
        GENERATED_BODY()

    public:
        CheckBox();
        LIBEFUNCTION(Property)
        bool IsChecked() const noexcept;
        // Programmatic changes do not emit OnCheckedChanged.
        LIBEFUNCTION(Property)
        void SetChecked(bool checked) noexcept;
        LIBEFUNCTION()
        virtual void OnClicked() override;
        LIBEFUNCTION()
        virtual void OnCheckedChanged(bool checked);
        virtual void Paint(SlatePaintContext& context) const override;

    protected:
        virtual SlateSize MeasureContent() noexcept override;

    private:
        bool m_checked = false;
    };
}
