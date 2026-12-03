#include "EditorWindowHost.h"

#include <algorithm>

namespace libe
{
    EditorWindowHost::EditorWindowHost(const SharedRef<EditorWindow>& window, const SharedPtr<Widget>& content)
        : Panel(2), m_window(window)
    {
        AddChild(window);
        try
        {
            if (content)
            {
                AddChild(content.AsRef());
            }
        }
        catch (...)
        {
            RemoveChild(*window);
            throw;
        }
    }

    EditorWindow* EditorWindowHost::GetWindow() const noexcept
    {
        auto* window = m_window.Get();
        return window && window->GetParent() == this ? window : nullptr;
    }

    SlateSize EditorWindowHost::MeasureContent() noexcept
    {
        SlateSize total;
        for (std::size_t index = 0; index < GetChildCount(); ++index)
        {
            const auto size = GetChild(index)->Measure();
            total.Width = std::max(total.Width, size.Width);
            total.Height = std::max(total.Height, size.Height);
        }
        return total;
    }

    void EditorWindowHost::ArrangeChildren(const SlateRect& bounds) noexcept
    {
        for (std::size_t index = 0; index < GetChildCount(); ++index)
        {
            GetChild(index)->Arrange(bounds);
        }
    }

    void EditorWindowHost::OnChildrenChanged() noexcept
    {
        if (GetWindow())
        {
            return;
        }

        // A destroyed window must not leave an empty tab or its contents attached.
        if (auto* parent = GetParent())
        {
            parent->RemoveChild(*this);
        }
        if (GetChildCount() != 0)
        {
            ClearChildren();
        }
    }
}
