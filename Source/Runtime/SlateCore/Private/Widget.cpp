#include "Widget.h"
#include "Panel.h"
#include <cmath>

namespace libe
{
    void Widget::AppendDraws(std::vector<SlateColorRect>&) const
    {
    }

    bool Widget::OnPointerButton(int, float, float, bool)
    {
        return false;
    }

    bool Widget::OnPointerMove(float, float)
    {
        return false;
    }

    bool Widget::OnPointerWheel(float, float, float, float, bool)
    {
        return false;
    }

    bool Widget::RoutePointerWheel(const SharedRef<Widget>& root, SlatePoint position,
        float horizontal, float vertical, bool isPrecise)
    {
        if (!root || !root->ContainsPoint(position.X, position.Y))
        {
            return false;
        }

        if (auto* panel = dynamic_cast<Panel*>(root.Get()))
        {
            // A handler may detach or destroy a widget before declining the event.
            std::vector<SharedPtr<Widget>> candidates;
            for (auto index = panel->GetChildCount(); index > 0; --index)
            {
                auto* child = panel->GetChild(index - 1);
                if (child->ContainsPoint(position.X, position.Y))
                {
                    candidates.push_back(child->AsRef());
                }
            }
            for (const auto& child : candidates)
            {
                if (child && child->GetParent() == panel &&
                    RoutePointerWheel(child.AsRef(), position, horizontal, vertical, isPrecise))
                {
                    return true;
                }
            }
        }

        if (!root)
        {
            return false;
        }
        const auto local = root->GetGeometry().RootToLocal(position);
        return root->OnPointerWheel(local.X, local.Y, horizontal, vertical, isPrecise);
    }

    bool Widget::OnKey(int, bool)
    {
        return false;
    }

    bool Widget::OnText(int)
    {
        return false;
    }

    void Widget::OnInputCanceled()
    {
    }

    void Widget::OnDestroy() noexcept
    {
        if (m_parent != nullptr)
        {
            m_parent->RemoveChild(*this);
        }

        DestroyChildren();
        m_paintCache.clear();
        m_overlayCache.clear();
    }

    void Widget::DestroyChildren() noexcept
    {
    }

    Panel* Widget::GetParent() noexcept
    {
        return m_parent;
    }

    const Panel* Widget::GetParent() const noexcept
    {
        return m_parent;
    }

    void Widget::InvalidateLayout(LayoutInvalidation reason) noexcept
    {
        InvalidatePaint();
        for (Widget* widget = this; widget != nullptr; widget = widget->m_parent)
        {
            widget->m_arrangeDirty = true;
            if (reason == LayoutInvalidation::Measure)
            {
                widget->m_measureDirty = true;
            }
        }
    }

    SlateSize Widget::Measure() noexcept
    {
        if (m_measureDirty)
        {
            m_desiredSize = MeasureContent();
            m_measureDirty = false;
        }

        return m_desiredSize;
    }

    void Widget::Arrange(const SlateRect& bounds) noexcept
    {
        check(std::isfinite(bounds.X) && std::isfinite(bounds.Y));
        check(std::isfinite(bounds.Width) && bounds.Width >= 0);
        check(std::isfinite(bounds.Height) && bounds.Height >= 0);

        if (m_parent != nullptr)
        {
            const auto parentBounds = m_parent->GetBounds();
            ArrangeInternal(bounds, m_parent->GetGeometry().MakeChild(SlateRect
            {
                bounds.X - parentBounds.X, bounds.Y - parentBounds.Y, bounds.Width, bounds.Height,
            }));
        }
        else if (m_hasRootGeometry)
        {
            auto geometry = m_geometry;
            geometry.LocalSize = SlateSize
            {
                bounds.Width, bounds.Height,
            };
            ArrangeInternal(bounds, geometry);
        }
        else
        {
            ArrangeInternal(bounds, SlateGeometry
            {
                .LocalSize =
                {
                    bounds.Width, bounds.Height,
                },
                .Origin =
                {
                    bounds.X, bounds.Y,
                },
                .ClipRect = bounds,
            });
        }
    }

    void Widget::ArrangeGeometry(const SlateGeometry& geometry, SlatePoint layoutOrigin) noexcept
    {
        check(m_parent == nullptr);
        check(std::isfinite(geometry.Scale) && geometry.Scale > 0);
        check(std::isfinite(geometry.Origin.X) && std::isfinite(geometry.Origin.Y));
        check(std::isfinite(geometry.LocalSize.Width) && geometry.LocalSize.Width >= 0);
        check(std::isfinite(geometry.LocalSize.Height) && geometry.LocalSize.Height >= 0);
        m_hasRootGeometry = true;
        ArrangeInternal(SlateRect
        {
            layoutOrigin.X, layoutOrigin.Y, geometry.LocalSize.Width, geometry.LocalSize.Height,
        }, geometry);
    }

    void Widget::ArrangeInternal(const SlateRect& bounds, const SlateGeometry& geometry) noexcept
    {
        Measure();
        if (m_arrangeDirty || m_bounds != bounds || m_geometry != geometry)
        {
            // Custom panel drawing may depend on newly arranged child bounds.
            InvalidatePaint();
            m_bounds = bounds;
            m_geometry = geometry;
            ArrangeChildren(bounds);
            m_arrangeDirty = false;
        }
    }

    const SlateGeometry& Widget::GetGeometry() const noexcept
    {
        return m_geometry;
    }

    void Widget::Paint(SlatePaintContext& context) const
    {
        // Compatibility for authored AppendDraws implementations. Native controls
        // override Paint directly and avoid this temporary adapter.
        std::vector<SlateColorRect> draws;
        AppendDraws(draws);
        for (const auto& draw : draws)
        {
            context.AddLayoutRect(draw);
        }
    }

    void Widget::PaintOverlay(SlatePaintContext&) const
    {
    }

    void Widget::InvalidatePaint() const noexcept
    {
        m_paintDirty = true;
        for (const Widget* widget = this; widget != nullptr; widget = widget->m_parent)
        {
            widget->m_subtreePaintDirty = true;
        }
    }

    bool Widget::HasPendingPaint() const noexcept
    {
        return m_subtreePaintDirty;
    }

    void Widget::UpdatePaintCache(const SlatePaintContext& parentContext) const
    {
        auto context = parentContext.WithGeometry(m_geometry, SlatePoint
        {
            m_bounds.X, m_bounds.Y,
        });
        const auto state = context.GetState();
        const bool stateChanged = state != m_paintState;
        if (!m_subtreePaintDirty && !stateChanged)
        {
            return;
        }

        m_subtreePaintDirty = false;
        try
        {
            if (m_paintDirty || stateChanged)
            {
                m_paintDirty = false;
                // Publish both buffers only after all custom drawing succeeds.
                std::vector<SlateColorRect> paint;
                std::vector<SlateColorRect> overlay;
                auto paintContext = context.WithOutput(paint);
                auto overlayContext = context.WithOutput(overlay);
                Paint(paintContext);
                PaintOverlay(overlayContext);
                m_paintCache.swap(paint);
                m_overlayCache.swap(overlay);
                m_paintState = state;
            }

            if (const auto* panel = dynamic_cast<const Panel*>(this))
            {
                for (std::size_t index = 0; index < panel->GetChildCount(); ++index)
                {
                    panel->GetChild(index)->UpdatePaintCache(context);
                }
            }
        }
        catch (...)
        {
            m_paintDirty = true;
            m_subtreePaintDirty = true;
            throw;
        }
    }

    void Widget::AppendPaintCache(SlatePaintContext& context) const
    {
        context.AppendPrepared(m_paintCache);
        if (const auto* panel = dynamic_cast<const Panel*>(this))
        {
            for (std::size_t index = 0; index < panel->GetChildCount(); ++index)
            {
                panel->GetChild(index)->AppendPaintCache(context);
            }
        }
        context.AppendPrepared(m_overlayCache);
    }

    void Widget::PaintTree(SlatePaintContext& context) const
    {
        UpdatePaintCache(context);
        AppendPaintCache(context);
    }

    SlatePoint Widget::RootToLayout(SlatePoint point) const noexcept
    {
        const auto local = m_geometry.RootToLocal(point);
        return SlatePoint
        {
            local.X + m_bounds.X, local.Y + m_bounds.Y,
        };
    }

    bool Widget::ContainsRect(const SlateRect& layoutRect, float x, float y) const noexcept
    {
        const auto point = RootToLayout(SlatePoint
        {
            x, y,
        });
        return ContainsPoint(x, y) && layoutRect.Contains(point.X, point.Y);
    }

    bool Widget::ContainsPoint(float x, float y) const noexcept
    {
        return m_geometry.Contains(SlatePoint
        {
            x, y,
        });
    }

    bool Widget::HasPendingLayout() const noexcept
    {
        return m_measureDirty || m_arrangeDirty;
    }

    SlateSize Widget::GetDesiredSize() const noexcept
    {
        return m_desiredSize;
    }

    SlateRect Widget::GetBounds() const noexcept
    {
        return m_bounds;
    }

    SlateSize Widget::MeasureContent() noexcept
    {
        return {};
    }

    void Widget::ArrangeChildren(const SlateRect&) noexcept
    {
    }
}
