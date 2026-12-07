#pragma once

#include "Panel.h"
#include "SizeBox.generated.h"

namespace libe
{
    // Overrides the desired size along either axis. The allocated rectangle comes from the parent.
    LIBECLASS()
    class SizeBox final : public Panel
    {
        GENERATED_BODY()

    public:
        SizeBox() noexcept;

        // Use -1 to measure that axis from the child.
        LIBEFUNCTION()
        void SetSizeOverride(float width, float height);

    protected:
        virtual SlateSize MeasureContent() noexcept override;
        virtual void ArrangeChildren(const SlateRect& bounds) noexcept override;

    private:
        SlateSize m_sizeOverride
        {
            -1, -1,
        };
    };
}
