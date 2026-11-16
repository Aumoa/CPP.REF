#include "Panel.h"
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace libe
{
    Panel::~Panel() noexcept
    {
        ClearChildren();
    }

    Widget& Panel::AddChild(std::unique_ptr<Widget>&& child)
    {
        ValidateChild(child.get());

        auto* result = child.get();
        m_children.push_back(std::move(child));
        result->m_parent = this;
        return *result;
    }

    void Panel::ValidateChild(const Widget* child) const
    {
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

    std::unique_ptr<Widget> Panel::RemoveChild(Widget& child) noexcept
    {
        const auto found = std::find_if(m_children.begin(), m_children.end(), [&child](const auto& candidate)
        {
            return candidate.get() == &child;
        });
        if (found == m_children.end())
        {
            return nullptr;
        }

        auto result = std::move(*found);
        m_children.erase(found);
        result->m_parent = nullptr;
        return result;
    }

    void Panel::ClearChildren() noexcept
    {
        for (auto& child : m_children)
        {
            child->m_parent = nullptr;
        }

        m_children.clear();
    }

    std::size_t Panel::GetChildCount() const noexcept
    {
        return m_children.size();
    }

    Widget* Panel::GetChild(std::size_t index) noexcept
    {
        return index < m_children.size() ? m_children[index].get() : nullptr;
    }

    const Widget* Panel::GetChild(std::size_t index) const noexcept
    {
        return index < m_children.size() ? m_children[index].get() : nullptr;
    }
}
