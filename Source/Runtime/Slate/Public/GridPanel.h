#pragma once

#include "NativeGameApi.h"
#include "Panel.h"
#include <span>
#include <vector>
#include "GridPanel.generated.h"

namespace libe
{
    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class SLATE_API GridPanel : public Panel
    {
        GENERATED_BODY()

    public:
        GridPanel() noexcept = default;

        // Slots default to column 0, row 0 with a span of one on each axis.
        LIBEFUNCTION()
        void SetSlot(const SharedRef<Widget>& child, int column, int row, int columnSpan, int rowSpan);
        LIBEFUNCTION()
        void SetSpacing(float horizontal, float vertical);

    protected:
        explicit GridPanel(bool uniform) noexcept;
        virtual SlateSize MeasureContent() noexcept final;
        virtual void ArrangeChildren(const SlateRect& bounds) noexcept final;

    private:
        struct Range
        {
            std::size_t Start = 0;
            std::size_t Count = 1;

            bool operator==(const Range&) const noexcept = default;
        };

        struct Slot
        {
            Range Columns;
            Range Rows;

            bool operator==(const Slot&) const noexcept = default;
        };

        struct Track
        {
            double Desired = 0;
            double Start = 0;
            double End = 0;
        };

        Slot GetSlot(std::size_t index) const noexcept;
        void FitTracks(std::span<Track> tracks, Range range, float desired, float spacing) const noexcept;
        static void ArrangeTracks(std::span<Track> tracks, float extent, float spacing) noexcept;

        std::vector<Track> m_columns;
        std::vector<Track> m_rows;
        SlateSize m_spacing;
        bool m_uniform = false;
    };
    LIBE_END_HOST_API
}
