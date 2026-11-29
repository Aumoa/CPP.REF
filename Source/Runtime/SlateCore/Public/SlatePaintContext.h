#pragma once

#include "SlateDrawData.h"
#include "SlateGeometry.h"
#include <vector>
#include <span>

namespace libe
{
    // Geometry and clip use the same output pixels as pointer input.
    class SlatePaintContext
    {
    public:
        struct State
        {
            SlateRect Clip;
            SlateGeometry Geometry;
            SlatePoint LayoutOrigin;
            float Opacity = 1;

            bool operator==(const State&) const noexcept = default;
        };

        State GetState() const noexcept;
        SlatePaintContext WithOutput(std::vector<SlateColorRect>& draws) const noexcept;
        void AppendPrepared(std::span<const SlateColorRect> draws) const;
        SlatePaintContext(std::vector<SlateColorRect>& draws, const SlateRect& clip) noexcept;
        SlatePaintContext WithClip(const SlateRect& clip) const noexcept;
        void AddRect(const SlateGeometry& geometry, const SlateRect& localBounds,
            SlateColorRect draw) const;
        SlatePaintContext WithGeometry(const SlateGeometry& geometry, SlatePoint layoutOrigin) const noexcept;
        SlatePaintContext WithLayoutClip(const SlateRect& layoutClip) const noexcept;
        SlatePaintContext WithOpacity(float opacity) const noexcept;
        SlateGeometry GetLayoutGeometry(const SlateRect& layoutRect) const noexcept;
        void AddLayoutRect(const SlateColorRect& draw) const;
        void AddRootRect(const SlateColorRect& draw) const;

    private:
        std::vector<SlateColorRect>& m_draws;
        SlateRect m_clip;
        SlateGeometry m_geometry;
        SlatePoint m_layoutOrigin;
        float m_opacity = 1;
    };
}
