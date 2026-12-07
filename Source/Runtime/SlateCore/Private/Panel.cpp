#include "Panel.h"
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace libe
{
    Panel::Panel(std::size_t childLimit) noexcept
        : m_childLimit(childLimit)
    {
    }

    Panel::~Panel() noexcept
    {
        m_isDestroying = true;
        ClearChildren();
    }

    void Panel::DestroyChildren() noexcept
    {
        m_isDestroying = true;
        ClearChildren();
    }

    SharedRef<Widget> Panel::AddChild(const SharedRef<Widget>& child)
    {
        return AttachChild(child, std::any());
    }

    SharedRef<Widget> Panel::AttachChild(const SharedRef<Widget>& child, std::any layout)
    {
        const auto lifetime = BorrowLifetime();
        ValidateChild(child.Get(), true);

        auto* result = child.Get();
        m_children.push_back(Child
        {
            child, result, std::move(layout),
        });
        result->m_parent = this;
        InvalidateLayout();
        OnChildrenChanged();
        return child;
    }

    void Panel::ValidateChild(const Widget* child, bool adding) const
    {
        if (m_isClearing || m_isDestroying)
        {
            throw std::logic_error("Cannot add children to an unavailable or cleaning Panel.");
        }

        if (!child || child->m_parent != nullptr)
        {
            throw std::invalid_argument("Child must be live and detached.");
        }

        if (adding && m_children.size() == m_childLimit)
        {
            throw std::logic_error("Panel child limit reached.");
        }

        for (const Widget* ancestor = this; ancestor != nullptr; ancestor = ancestor->GetParent())
        {
            if (ancestor == child)
            {
                throw std::invalid_argument("Adding an ancestor would create a widget cycle.");
            }
        }

    }

    SharedPtr<Widget> Panel::RemoveChild(Widget& child) noexcept
    {
        const auto lifetime = BorrowLifetime();
        if (m_isClearing || m_isDestroying)
        {
            return nullptr;
        }

        const auto found = std::find_if(m_children.begin(), m_children.end(), [&child](const auto& candidate)
        {
            return candidate.Pointer == &child;
        });
        if (found == m_children.end())
        {
            return nullptr;
        }

        auto result = std::move(found->Value);
        child.m_parent = nullptr;
        m_children.erase(found);
        InvalidateLayout();
        OnChildrenChanged();
        return result;
    }

    SharedPtr<Widget> Panel::ReplaceChild(Widget& child, const SharedRef<Widget>& replacement)
    {
        const auto lifetime = BorrowLifetime();
        ValidateChild(replacement.Get(), false);
        const auto found = std::ranges::find(m_children, &child, &Child::Pointer);
        if (found == m_children.end())
        {
            throw std::invalid_argument("The widget is not a child of this Panel.");
        }

        auto detached = std::move(found->Value);
        child.m_parent = nullptr;
        found->Value = replacement;
        found->Pointer = replacement.Get();
        found->Pointer->m_parent = this;
        InvalidateLayout();
        OnChildrenChanged();
        return detached;
    }

    SharedPtr<Widget> Panel::DetachChild(const SharedRef<Widget>& child) noexcept
    {
        auto* value = child.Get();
        return value ? RemoveChild(*value) : nullptr;
    }

    void Panel::ClearChildren() noexcept
    {
        const auto lifetime = BorrowLifetime();
        if (m_isClearing)
        {
            return;
        }

        m_isClearing = true;
        // Empty storage and detach every child before any destructor can reenter.
        auto children = std::move(m_children);
        m_children.clear();
        for (auto& child : children)
        {
            child.Pointer->m_parent = nullptr;
        }

        InvalidateLayout();
        OnChildrenChanged();
        for (auto& child : children)
        {
            child.Value.Destroy();
        }

        // Release invalid handles while cleanup is still guarded.
        children.clear();
        m_isClearing = false;
    }

    std::size_t Panel::GetChildCount() const noexcept
    {
        return m_children.size();
    }

    Widget* Panel::GetChild(std::size_t index) noexcept
    {
        return index < m_children.size() ? m_children[index].Value.Get() : nullptr;
    }

    const Widget* Panel::GetChild(std::size_t index) const noexcept
    {
        return index < m_children.size() ? m_children[index].Value.Get() : nullptr;
    }

    std::any& Panel::GetChildLayout(Widget& child)
    {
        const auto found = std::ranges::find(m_children, &child, &Child::Pointer);
        if (found == m_children.end())
        {
            throw std::invalid_argument("The widget is not a child of this Panel.");
        }
        return found->Layout;
    }

    void Panel::OnChildrenChanged() noexcept
    {
    }
}
