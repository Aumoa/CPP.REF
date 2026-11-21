#include "Panel.h"
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace libe
{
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

    SharedPtr<Widget> Panel::AddChild(const SharedPtr<Widget>& child)
    {
        const auto lifetime = BorrowLifetime();
        ValidateChild(child.Get());

        auto* result = child.Get();
        m_children.push_back(Child
        {
            child, result,
        });
        result->m_parent = this;
        return child;
    }

    void Panel::ValidateChild(const Widget* child) const
    {
        if (m_isClearing || m_isDestroying)
        {
            throw std::logic_error("Cannot add children to an unavailable or cleaning Panel.");
        }

        if (!child || child->m_parent != nullptr)
        {
            throw std::invalid_argument("Child must be non-null and detached.");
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
        return result;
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

    SharedPtr<Widget> Panel::GetChildReference(std::size_t index) noexcept
    {
        return index < m_children.size() ? m_children[index].Value : SharedPtr<Widget>();
    }

    SharedPtr<const Widget> Panel::GetChildReference(std::size_t index) const noexcept
    {
        return index < m_children.size() ? SharedPtr<const Widget>(m_children[index].Value) : SharedPtr<const Widget>();
    }

    const Widget* Panel::GetChild(std::size_t index) const noexcept
    {
        return index < m_children.size() ? m_children[index].Value.Get() : nullptr;
    }
}
