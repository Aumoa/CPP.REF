#include "GridPanel.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace libe
{
    namespace
    {
        constexpr int kMaxTrackCount = 4096;
    }

    GridPanel::GridPanel(bool uniform) noexcept : m_uniform(uniform)
    {
    }

    void GridPanel::SetSlot(const SharedRef<Widget>& child, int column, int row, int columnSpan, int rowSpan)
    {
        if (column < 0 || row < 0 || column >= kMaxTrackCount || row >= kMaxTrackCount ||
            columnSpan < 1 || rowSpan < 1 || columnSpan > kMaxTrackCount - column || rowSpan > kMaxTrackCount - row)
        {
            throw std::invalid_argument("Grid slots must cover one or more tracks within the 4096-track limit on each axis.");
        }

        SetChildLayout(*child, Slot
        {
            .Columns =
            {
                static_cast<std::size_t>(column), static_cast<std::size_t>(columnSpan),
            },
            .Rows =
            {
                static_cast<std::size_t>(row), static_cast<std::size_t>(rowSpan),
            },
        });
    }

    void GridPanel::SetSpacing(float horizontal, float vertical)
    {
        if (!std::isfinite(horizontal) || !std::isfinite(vertical) || horizontal < 0 || vertical < 0)
        {
            throw std::invalid_argument("Grid spacing must be finite and nonnegative.");
        }

        const SlateSize spacing
        {
            horizontal, vertical,
        };
        if (m_spacing != spacing)
        {
            m_spacing = spacing;
            InvalidateLayout();
        }
    }

    GridPanel::Slot GridPanel::GetSlot(std::size_t index) const noexcept
    {
        if (const auto* slot = GetChildLayout<Slot>(index))
        {
            return *slot;
        }
        return Slot();
    }

    SlateSize GridPanel::MeasureContent() noexcept
    {
        std::size_t columns = 0;
        std::size_t rows = 0;
        for (std::size_t index = 0; index < GetChildCount(); ++index)
        {
            const auto slot = GetSlot(index);
            columns = std::max(columns, slot.Columns.Start + slot.Columns.Count);
            rows = std::max(rows, slot.Rows.Start + slot.Rows.Count);
            GetChild(index)->Measure();
        }
        m_columns.assign(columns, Track());
        m_rows.assign(rows, Track());

        // Establish single-cell sizes before distributing extra space required by spanning slots.
        for (const bool spans : {false, true})
        {
            for (std::size_t index = 0; index < GetChildCount(); ++index)
            {
                const auto slot = GetSlot(index);
                const auto desired = GetChild(index)->GetDesiredSize();
                if ((slot.Columns.Count > 1) == spans)
                {
                    FitTracks(m_columns, slot.Columns, desired.Width, m_spacing.Width);
                }
                if ((slot.Rows.Count > 1) == spans)
                {
                    FitTracks(m_rows, slot.Rows, desired.Height, m_spacing.Height);
                }
            }
        }

        const auto measureAxis = [this](std::span<Track> tracks, float spacing)
        {
            if (tracks.empty())
            {
                return 0.0f;
            }

            const auto uniformSize = tracks.front().Desired;
            double desired = static_cast<double>(spacing) * (tracks.size() - 1);
            for (auto& track : tracks)
            {
                if (m_uniform)
                {
                    track.Desired = uniformSize;
                }
                desired += track.Desired;
            }
            return static_cast<float>(desired);
        };
        return SlateSize
        {
            measureAxis(m_columns, m_spacing.Width), measureAxis(m_rows, m_spacing.Height),
        };
    }

    void GridPanel::FitTracks(std::span<Track> tracks, Range range, float desired, float spacing) const noexcept
    {
        const double content = static_cast<double>(desired) - static_cast<double>(spacing) * (range.Count - 1);
        if (m_uniform)
        {
            auto& uniformSize = tracks.front().Desired;
            uniformSize = std::max(uniformSize, content / range.Count);
            return;
        }

        const auto cells = tracks.subspan(range.Start, range.Count);
        double remaining = content;
        for (const auto& cell : cells)
        {
            remaining -= cell.Desired;
        }
        if (remaining > 0)
        {
            const double extra = remaining / range.Count;
            for (auto& cell : cells)
            {
                cell.Desired += extra;
            }
        }
    }

    void GridPanel::ArrangeTracks(std::span<Track> tracks, float extent, float spacing) noexcept
    {
        if (tracks.empty())
        {
            return;
        }

        const double gaps = static_cast<double>(tracks.size() - 1);
        const double gap = gaps > 0 ? std::min<double>(spacing, extent / gaps) : 0;
        const double available = std::max(0.0, extent - gap * gaps);
        double desired = 0;
        for (const auto& track : tracks)
        {
            desired += track.Desired;
        }

        const double scale = desired > available ? available / desired : 1;
        const double extra = std::max(0.0, available - desired) / tracks.size();
        double position = 0;
        for (auto& track : tracks)
        {
            track.Start = std::min<double>(position, extent);
            track.End = std::min<double>(position + track.Desired * scale + extra, extent);
            position = track.End + gap;
        }
    }

    void GridPanel::ArrangeChildren(const SlateRect& bounds) noexcept
    {
        ArrangeTracks(m_columns, bounds.Width, m_spacing.Width);
        ArrangeTracks(m_rows, bounds.Height, m_spacing.Height);

        for (std::size_t index = 0; index < GetChildCount(); ++index)
        {
            const auto slot = GetSlot(index);
            const double left = m_columns[slot.Columns.Start].Start;
            const double top = m_rows[slot.Rows.Start].Start;
            const double right = m_columns[slot.Columns.Start + slot.Columns.Count - 1].End;
            const double bottom = m_rows[slot.Rows.Start + slot.Rows.Count - 1].End;
            GetChild(index)->Arrange(SlateRect
            {
                bounds.X + static_cast<float>(left), bounds.Y + static_cast<float>(top),
                static_cast<float>(right - left), static_cast<float>(bottom - top),
            });
        }
    }
}
