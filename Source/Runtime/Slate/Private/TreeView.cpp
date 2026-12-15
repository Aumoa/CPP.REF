#include "TreeView.h"

#include "PlatformEvent.h"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace libe
{
    TreeView::TreeView(std::shared_ptr<FontFace> font,
        std::span<const std::shared_ptr<FontFace>> fallbackFonts, float topPadding)
        : m_font(std::move(font))
        , m_fallbackFonts(fallbackFonts.begin(), fallbackFonts.end())
        , m_topPadding(topPadding)
    {
    }

    void TreeView::SetItems(std::vector<Item> items)
    {
        std::vector<std::optional<std::size_t>> parents;
        std::vector<std::size_t> ancestors;
        std::unordered_set<ItemKey> collapsed;
        parents.reserve(items.size());
        m_visible.reserve(items.size());

        for (std::size_t index = 0; index < items.size(); ++index)
        {
            const auto& item = items[index];
            check(item.Depth <= ancestors.size());
            ancestors.resize(item.Depth);
            parents.push_back(ancestors.empty() ? std::nullopt : std::optional(ancestors.back()));
            ancestors.push_back(index);
            if (m_collapsed.contains(item.Key))
            {
                collapsed.insert(item.Key);
            }
        }

        m_items = std::move(items);
        m_parents = std::move(parents);
        m_collapsed = std::move(collapsed);
        m_selected.reset();
        m_dropIndicator.reset();
        RebuildVisibleItems();
    }

    void TreeView::SetItemText(std::size_t item, String text)
    {
        if (m_items[item].Text != text)
        {
            m_items[item].Text = std::move(text);
            InvalidatePaint();
        }
    }

    void TreeView::SetSelectedItem(std::optional<std::size_t> item) noexcept
    {
        if (m_selected != item)
        {
            m_selected = item;
            InvalidatePaint();
        }
    }

    void TreeView::SetMarkedItem(std::optional<std::size_t> item) noexcept
    {
        SetDropIndicator(item ? std::optional(DropTarget
        {
            .Item = item,
        }) : std::nullopt);
    }

    void TreeView::SetDropIndicator(std::optional<DropTarget> target) noexcept
    {
        if (m_dropIndicator != target)
        {
            m_dropIndicator = target;
            InvalidatePaint();
        }
    }

    std::optional<std::size_t> TreeView::GetSelectedItem() const noexcept
    {
        return m_selected;
    }

    std::optional<std::size_t> TreeView::GetParentItem(std::size_t item) const noexcept
    {
        return m_parents[item];
    }

    std::optional<std::size_t> TreeView::GetAdjacentItem(std::optional<std::size_t> item, bool forward) const noexcept
    {
        if (m_visible.empty())
        {
            return std::nullopt;
        }
        while (item)
        {
            const auto position = std::ranges::lower_bound(m_visible, *item);
            if (position != m_visible.end() && *position == *item)
            {
                if (forward)
                {
                    return std::next(position) != m_visible.end() ? std::optional(*std::next(position)) : item;
                }
                return position != m_visible.begin() ? std::optional(*std::prev(position)) : item;
            }
            item = GetParentItem(*item);
            if (item && std::ranges::binary_search(m_visible, *item))
            {
                return item;
            }
        }
        return forward ? m_visible.front() : m_visible.back();
    }

    bool TreeView::HasChildren(std::size_t item) const noexcept
    {
        return item + 1 < m_parents.size() && m_parents[item + 1] == item;
    }

    bool TreeView::IsExpanded(std::size_t item) const noexcept
    {
        return HasChildren(item) && !m_collapsed.contains(m_items[item].Key);
    }

    bool TreeView::SetExpanded(std::size_t item, bool expanded)
    {
        if (!HasChildren(item) || expanded == IsExpanded(item))
        {
            return false;
        }

        if (expanded)
        {
            m_collapsed.erase(m_items[item].Key);
        }
        else
        {
            m_collapsed.insert(m_items[item].Key);
        }
        RebuildVisibleItems();
        return true;
    }

    void TreeView::RevealItem(std::size_t item)
    {
        bool changed = false;
        for (auto parent = GetParentItem(item); parent; parent = GetParentItem(*parent))
        {
            changed |= m_collapsed.erase(m_items[*parent].Key) != 0;
        }
        if (changed)
        {
            RebuildVisibleItems();
        }

        const auto position = static_cast<std::size_t>(std::ranges::lower_bound(m_visible, item) - m_visible.begin());
        const auto capacity = std::max<std::size_t>(1, GetCapacity());
        if (position < m_first)
        {
            m_first = position;
            InvalidatePaint();
        }
        else if (position - m_first >= capacity)
        {
            m_first = position - capacity + 1;
            InvalidatePaint();
        }
    }

    bool TreeView::ScrollRows(int rows) noexcept
    {
        const auto before = m_first;
        m_first = static_cast<std::size_t>(std::clamp(
            static_cast<int64_t>(before) + rows, int64_t{0}, static_cast<int64_t>(GetLastScrollPosition())));
        if (m_first != before)
        {
            InvalidatePaint();
        }
        return m_first != before;
    }

    std::optional<std::size_t> TreeView::HitTest(float x, float y) const noexcept
    {
        const auto local = GetGeometry().RootToLocal(SlatePoint
        {
            x, y,
        });
        if (!ContainsPoint(x, y) || local.Y < m_topPadding)
        {
            return std::nullopt;
        }

        const auto row = m_first + static_cast<std::size_t>((local.Y - m_topPadding) / kRowHeight);
        return row < m_visible.size() ? std::optional(m_visible[row]) : std::nullopt;
    }

    std::optional<TreeView::DropTarget> TreeView::FindDropTarget(float x, float y) const noexcept
    {
        const auto point = GetGeometry().RootToLocal(SlatePoint
        {
            x, y,
        });
        if (!ContainsPoint(x, y) || point.Y < m_topPadding)
        {
            return std::nullopt;
        }

        const auto item = HitTest(x, y);
        if (!item)
        {
            return DropTarget();
        }

        const auto rect = GetVisibleItemRect(*item);
        const auto offset = point.Y - rect.Y;
        constexpr float kEdgeHeight = 5;
        auto zone = DropZone::On;
        if (offset < kEdgeHeight)
        {
            zone = DropZone::Before;
        }
        else if (offset >= rect.Height - kEdgeHeight)
        {
            zone = DropZone::After;
        }
        return DropTarget
        {
            .Item = item,
            .Zone = zone,
            .Depth = GetDepthAt(*item, x),
        };
    }

    bool TreeView::ToggleDisclosureAt(float x, float y)
    {
        const auto item = HitTest(x, y);
        if (!item || !HasChildren(*item))
        {
            return false;
        }

        const auto local = GetGeometry().RootToLocal(SlatePoint
        {
            x, y,
        });
        const auto left = GetDisclosureX(*item);
        return local.X >= left && local.X < left + kDisclosureWidth && SetExpanded(*item, !IsExpanded(*item));
    }

    SlateRect TreeView::GetVisibleItemRect(std::size_t item) const noexcept
    {
        const auto position = std::ranges::lower_bound(m_visible, item);
        if (position == m_visible.end() || *position != item)
        {
            return {};
        }

        const auto offset = (position - m_visible.begin()) - static_cast<std::ptrdiff_t>(m_first);
        const auto top = m_topPadding + static_cast<float>(offset) * kRowHeight;
        const auto size = GetGeometry().LocalSize;
        return top >= m_topPadding && top < size.Height ? SlateRect
        {
            0, top, size.Width, kRowHeight,
        } : SlateRect();
    }

    uint32_t TreeView::GetDepthAt(std::size_t item, float x) const noexcept
    {
        const auto local = GetGeometry().RootToLocal(SlatePoint
        {
            x, 0,
        });
        const auto offset = std::max(0.0f, local.X - kDisclosureWidth);
        return offset >= GetIndentDepth(item) * kIndent ? m_items[item].Depth : static_cast<uint32_t>(offset / kIndent);
    }

    bool TreeView::OnPointerButton(int button, float x, float y, bool isDown)
    {
        if (button != static_cast<int>(MouseButton::Left) || !isDown)
        {
            return false;
        }
        const auto point = GetGeometry().LocalToRoot(SlatePoint
        {
            x, y,
        });
        if (!ToggleDisclosureAt(point.X, point.Y))
        {
            SetSelectedItem(HitTest(point.X, point.Y));
        }
        return true;
    }

    bool TreeView::OnPointerWheel(float, float, float, float vertical, bool)
    {
        return ScrollRows(static_cast<int>(std::round(-vertical * 3)));
    }

    void TreeView::Paint(SlatePaintContext& context) const
    {
        constexpr std::array<float, 4> kSelectionColor
        {
            0.045f, 0.13f, 0.24f, 1,
        };
        constexpr std::array<float, 4> kMarkColor
        {
            0, 0.85f, 0.95f, 1,
        };
        constexpr std::array<float, 4> kDisclosureColor
        {
            0.46f, 0.52f, 0.60f, 1,
        };
        const auto& geometry = GetGeometry();
        const auto size = geometry.LocalSize;
        const auto fill = [&](const SlateRect& rect, const std::array<float, 4>& color)
        {
            context.AddRect(geometry, rect, SlateColorRect
            {
                .Color = color,
            });
        };

        auto top = m_topPadding;
        for (auto position = m_first; position < m_visible.size() && top < size.Height; ++position, top += kRowHeight)
        {
            const auto index = m_visible[position];
            const auto& item = m_items[index];
            if (m_selected == index || item.Background)
            {
                fill(SlateRect
                {
                    0, top, size.Width, kRowHeight,
                }, m_selected == index ? kSelectionColor : *item.Background);
            }
            if (m_dropIndicator && m_dropIndicator->Item == index)
            {
                if (m_dropIndicator->Zone == DropZone::On)
                {
                    fill(SlateRect
                    {
                        0, top, 3, kRowHeight,
                    }, kMarkColor);
                }
                else
                {
                    constexpr float kLineHeight = 2;
                    const auto left = GetDisclosureX(index);
                    auto edge = top;
                    if (m_dropIndicator->Zone == DropZone::After)
                    {
                        edge += kRowHeight - kLineHeight;
                    }
                    fill(SlateRect
                    {
                        left, edge, size.Width - left, kLineHeight,
                    }, kMarkColor);
                }
            }

            const auto disclosureX = GetDisclosureX(index);
            if (HasChildren(index))
            {
                fill(SlateRect
                {
                    disclosureX + 4, top + 10, 8, 2,
                }, kDisclosureColor);
                if (!IsExpanded(index))
                {
                    fill(SlateRect
                    {
                        disclosureX + 7, top + 7, 2, 8,
                    }, kDisclosureColor);
                }
            }

            const auto contentX = disclosureX + kDisclosureWidth;
            if (contentX < size.Width)
            {
                const auto row = geometry.MakeChild(SlateRect
                {
                    0, top, size.Width, kRowHeight,
                });
                PaintItem(context, row.MakeChild(SlateRect
                {
                    contentX, 0, size.Width - contentX, kRowHeight,
                }), item, position - m_first);
            }
        }
    }

    void TreeView::PaintItem(SlatePaintContext& context, const SlateGeometry& content,
        const Item& item, std::size_t visibleSlot) const
    {
        if (visibleSlot >= m_labels.size())
        {
            m_labels.resize(visibleSlot + 1);
        }
        auto& label = m_labels[visibleSlot];
        auto text = TextBlock::ReplaceUnsupportedGlyphs(item.Text, *m_font, m_fallbackFonts);
        if (!label)
        {
            constexpr std::array<float, 4> kTextColor
            {
                0.78f, 0.82f, 0.88f, 1,
            };
            label = MakeShared<TextBlock>(std::move(text), m_font, 16.0f, kTextColor, m_fallbackFonts);
        }
        else
        {
            label->SetText(std::move(text));
        }
        label->Paint(context, content.MakeChild(SlateRect
        {
            0, 3, content.LocalSize.Width, kRowHeight - 3,
        }));
    }

    void TreeView::ArrangeChildren(const SlateRect&) noexcept
    {
        m_first = std::min(m_first, GetLastScrollPosition());
    }

    std::size_t TreeView::GetCapacity() const noexcept
    {
        return static_cast<std::size_t>(std::max(0.0f, GetGeometry().LocalSize.Height - m_topPadding) / kRowHeight);
    }

    std::size_t TreeView::GetLastScrollPosition() const noexcept
    {
        return m_visible.size() - std::min(m_visible.size(), std::max<std::size_t>(1, GetCapacity()));
    }

    uint32_t TreeView::GetIndentDepth(std::size_t item) const noexcept
    {
        return std::min(m_items[item].Depth, static_cast<uint32_t>(GetGeometry().LocalSize.Width / 32));
    }

    float TreeView::GetDisclosureX(std::size_t item) const noexcept
    {
        return GetIndentDepth(item) * kIndent;
    }

    void TreeView::RebuildVisibleItems()
    {
        m_visible.clear();
        std::optional<uint32_t> collapsedDepth;
        for (std::size_t index = 0; index < m_items.size(); ++index)
        {
            const auto& item = m_items[index];
            if (collapsedDepth && item.Depth > *collapsedDepth)
            {
                continue;
            }
            m_visible.push_back(index);
            collapsedDepth = HasChildren(index) && !IsExpanded(index) ? std::optional(item.Depth) : std::nullopt;
        }
        m_first = std::min(m_first, GetLastScrollPosition());
        InvalidatePaint();
    }
}
