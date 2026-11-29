#include "SlatePaintContext.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace libe
{
    SlatePaintContext::SlatePaintContext(std::vector<SlateColorRect>& draws, const SlateRect& clip) noexcept
        : m_draws(draws)
        , m_clip(clip)
        , m_geometry
        {
            .ClipRect = clip,
        }
    {
    }

    SlatePaintContext::State SlatePaintContext::GetState() const noexcept
    {
        return State
        {
            m_clip, m_geometry, m_layoutOrigin, m_opacity,
        };
    }

    SlatePaintContext SlatePaintContext::WithOutput(std::vector<SlateColorRect>& draws) const noexcept
    {
        SlatePaintContext context(draws, m_clip);
        context.m_geometry = m_geometry;
        context.m_layoutOrigin = m_layoutOrigin;
        context.m_opacity = m_opacity;
        return context;
    }

    void SlatePaintContext::AppendPrepared(std::span<const SlateColorRect> draws) const
    {
        m_draws.insert(m_draws.end(), draws.begin(), draws.end());
    }

    SlatePaintContext SlatePaintContext::WithClip(const SlateRect& clip) const noexcept
    {
        auto context = *this;
        context.m_clip = IntersectSlateRects(m_clip, clip);
        return context;
    }

    SlatePaintContext SlatePaintContext::WithGeometry(const SlateGeometry& geometry, SlatePoint layoutOrigin) const noexcept
    {
        auto context = WithClip(geometry.GetVisibleBounds());
        context.m_geometry = geometry;
        context.m_layoutOrigin = layoutOrigin;
        return context;
    }

    SlateGeometry SlatePaintContext::GetLayoutGeometry(const SlateRect& layoutRect) const noexcept
    {
        auto geometry = m_geometry.MakeChild(SlateRect
        {
            layoutRect.X - m_layoutOrigin.X, layoutRect.Y - m_layoutOrigin.Y,
            layoutRect.Width, layoutRect.Height,
        });
        geometry.ClipRect = m_clip;
        return geometry;
    }

    SlatePaintContext SlatePaintContext::WithLayoutClip(const SlateRect& layoutClip) const noexcept
    {
        return WithClip(GetLayoutGeometry(layoutClip).GetRootBounds());
    }

    SlatePaintContext SlatePaintContext::WithOpacity(float opacity) const noexcept
    {
        auto context = *this;
        context.m_opacity *= opacity;
        return context;
    }

    void SlatePaintContext::AddLayoutRect(const SlateColorRect& draw) const
    {
        const SlateRect bounds
        {
            static_cast<float>(draw.X), static_cast<float>(draw.Y),
            static_cast<float>(draw.Width), static_cast<float>(draw.Height),
        };
        AddRect(GetLayoutGeometry(bounds), SlateRect
        {
            0, 0, bounds.Width, bounds.Height,
        }, draw);
    }

    void SlatePaintContext::AddRect(const SlateGeometry& geometry, const SlateRect& localBounds,
        SlateColorRect draw) const
    {
        const auto bounds = geometry.LocalToRoot(localBounds);
        const auto visible = IntersectSlateRects(bounds,
            IntersectSlateRects(m_clip, geometry.GetVisibleBounds()));
        const float left = std::ceil(std::max(0.0f, visible.X));
        const float top = std::ceil(std::max(0.0f, visible.Y));
        const float right = std::floor(visible.X + visible.Width);
        const float bottom = std::floor(visible.Y + visible.Height);
        if (left >= right || top >= bottom)
        {
            return;
        }

        check(right < static_cast<float>(std::numeric_limits<int32_t>::max()));
        check(bottom < static_cast<float>(std::numeric_limits<int32_t>::max()));
        draw.Color[3] *= m_opacity;
        const auto uv = draw.SourceBounds;
        draw.X = static_cast<uint32_t>(left);
        draw.Y = static_cast<uint32_t>(top);
        draw.Width = static_cast<uint32_t>(right - left);
        draw.Height = static_cast<uint32_t>(bottom - top);
        draw.SourceBounds =
        {
            std::lerp(uv[0], uv[2], (left - bounds.X) / bounds.Width),
            std::lerp(uv[1], uv[3], (top - bounds.Y) / bounds.Height),
            std::lerp(uv[0], uv[2], (right - bounds.X) / bounds.Width),
            std::lerp(uv[1], uv[3], (bottom - bounds.Y) / bounds.Height),
        };
        m_draws.push_back(std::move(draw));
    }

    void SlatePaintContext::AddRootRect(const SlateColorRect& draw) const
    {
        const SlateRect bounds
        {
            static_cast<float>(draw.X), static_cast<float>(draw.Y),
            static_cast<float>(draw.Width), static_cast<float>(draw.Height),
        };
        AddRect(SlateGeometry
        {
            .LocalSize =
            {
                bounds.Width, bounds.Height,
            },
            .Origin =
            {
                bounds.X, bounds.Y,
            },
            .ClipRect = m_clip,
        }, SlateRect
        {
            0, 0, bounds.Width, bounds.Height,
        }, draw);
    }
}
