#include "GameViewport.h"
#include <algorithm>
#include <cmath>

namespace libe
{
    namespace
    {
        bool IsAttachedTo(const Widget& widget, const GameViewport& viewport) noexcept
        {
            const Widget* current = &widget;
            while (current && current != &viewport)
            {
                current = current->GetParent();
            }
            return current == &viewport;
        }

        void PaintTree(Widget& widget, const SlateRect& clip, std::vector<SlateColorRect>& draws)
        {
            const auto start = draws.size();
            widget.AppendDraws(draws);
            for (auto index = start; index < draws.size(); ++index)
            {
                auto& draw = draws[index];
                const float left = std::max(static_cast<float>(draw.X), clip.X);
                const float top = std::max(static_cast<float>(draw.Y), clip.Y);
                const float right = std::min(static_cast<float>(draw.X + draw.Width), clip.X + clip.Width);
                const float bottom = std::min(static_cast<float>(draw.Y + draw.Height), clip.Y + clip.Height);
                if (right <= left || bottom <= top)
                {
                    draw.Width = 0;
                    draw.Height = 0;
                    continue;
                }
                const auto source = draw.SourceBounds;
                draw.SourceBounds =
                {
                    std::lerp(source[0], source[2], (left - draw.X) / draw.Width),
                    std::lerp(source[1], source[3], (top - draw.Y) / draw.Height),
                    std::lerp(source[0], source[2], (right - draw.X) / draw.Width),
                    std::lerp(source[1], source[3], (bottom - draw.Y) / draw.Height),
                };
                draw.X = static_cast<uint32_t>(left);
                draw.Y = static_cast<uint32_t>(top);
                draw.Width = static_cast<uint32_t>(right - left);
                draw.Height = static_cast<uint32_t>(bottom - top);
            }
            if (auto* panel = dynamic_cast<Panel*>(&widget))
            {
                for (std::size_t index = 0; index < panel->GetChildCount(); ++index)
                {
                    PaintTree(*panel->GetChild(index), clip, draws);
                }
            }
        }

        SharedPtr<Widget> RouteButton(const SharedRef<Widget>& widget, const MouseButtonEvent& button)
        {
            const auto bounds = widget->GetBounds();
            if (!bounds.Contains(static_cast<float>(button.X), static_cast<float>(button.Y)))
            {
                return nullptr;
            }
            std::vector<SharedPtr<Widget>> children;
            if (auto* panel = dynamic_cast<Panel*>(widget.Get()))
            {
                for (std::size_t index = 0; index < panel->GetChildCount(); ++index)
                {
                    children.push_back(panel->GetChild(index)->AsRef());
                }
            }
            for (auto it = children.rbegin(); it != children.rend(); ++it)
            {
                if (*it)
                {
                    if (auto handled = RouteButton(it->AsRef(), button))
                    {
                        return handled;
                    }
                }
            }
            if (widget && widget->OnPointerButton(static_cast<int>(button.Button),
                button.X - bounds.X, button.Y - bounds.Y, button.IsDown))
            {
                return widget.AsPtr();
            }
            return nullptr;
        }
    }

    void GameViewport::AddWidgetAtOrder(const SharedRef<Widget>& widget, int zOrder)
    {
        std::erase_if(m_layers, [](const Layer& layer)
        {
            return layer.Content.IsExpired();
        });
        m_layers.reserve(m_layers.size() + 1);
        AddChild(widget);
        m_layers.push_back(Layer
        {
            widget, zOrder,
        });
        std::stable_sort(m_layers.begin(), m_layers.end(), [](const Layer& a, const Layer& b)
        {
            return a.ZOrder < b.ZOrder;
        });
    }

    void GameViewport::RemoveWidget(const SharedRef<Widget>& widget)
    {
        CancelInput();
        RemoveChild(*widget);
        std::erase_if(m_layers, [&](const Layer& layer)
        {
            return layer.Content.IsExpired() || layer.Content.Lock() == widget.AsPtr();
        });
    }

    void GameViewport::ArrangeChildren(const SlateRect& bounds) noexcept
    {
        for (std::size_t index = 0; index < GetChildCount(); ++index)
        {
            auto* child = GetChild(index);
            child->Measure();
            child->Arrange(bounds);
        }
    }

    void GameViewport::AppendViewportDraws(std::vector<SlateColorRect>& draws)
    {
        const auto layers = m_layers;
        for (const auto& layer : layers)
        {
            if (auto widget = layer.Content.Lock(); widget && widget->GetParent() == this)
            {
                PaintTree(*widget, GetBounds(), draws);
            }
        }
    }

    void GameViewport::CancelInput()
    {
        auto capture = m_capture.Lock();
        auto focus = m_focus.Lock();
        m_capture.Reset();
        m_focus.Reset();
        if (capture)
        {
            capture->OnInputCanceled();
        }
        if (focus && focus != capture)
        {
            focus->OnInputCanceled();
        }
    }

    bool GameViewport::RouteInput(const PlatformEvent& event)
    {
        const auto lifetime = BorrowLifetime();
        const auto capture = m_capture.Lock();
        const auto focusOwner = m_focus.Lock();
        if ((capture && !IsAttachedTo(*capture, *this)) ||
            (focusOwner && !IsAttachedTo(*focusOwner, *this)))
        {
            CancelInput();
        }
        if (const auto* focus = std::get_if<FocusEvent>(&event); focus && !focus->IsFocused)
        {
            CancelInput();
            return false;
        }
        if (const auto* button = std::get_if<MouseButtonEvent>(&event))
        {
            if (button->IsCanceled)
            {
                CancelInput();
                return true;
            }
            if (auto captured = m_capture.Lock())
            {
                const auto bounds = captured->GetBounds();
                if (!button->IsDown)
                {
                    m_capture.Reset();
                }
                captured->OnPointerButton(static_cast<int>(button->Button),
                    button->X - bounds.X, button->Y - bounds.Y, button->IsDown);
                return true;
            }
            if (!GetBounds().Contains(static_cast<float>(button->X), static_cast<float>(button->Y)))
            {
                return false;
            }
            const auto layers = m_layers;
            for (auto it = layers.rbegin(); it != layers.rend(); ++it)
            {
                auto widget = it->Content.Lock();
                if (widget && widget->GetParent() == this)
                {
                    if (auto handled = RouteButton(widget.AsRef(), *button))
                    {
                        if (!IsAttachedTo(*handled, *this))
                        {
                            return true;
                        }
                        m_focus = handled;
                        if (button->IsDown)
                        {
                            m_capture = handled;
                        }
                        return true;
                    }
                }
            }
            CancelInput();
        }
        if (const auto* move = std::get_if<MouseMoveEvent>(&event))
        {
            if (auto captured = m_capture.Lock())
            {
                const auto bounds = captured->GetBounds();
                captured->OnPointerMove(move->X - bounds.X, move->Y - bounds.Y);
                return true;
            }
        }
        if (auto focus = m_focus.Lock())
        {
            if (const auto* key = std::get_if<KeyEvent>(&event))
            {
                return focus->OnKey(static_cast<int>(key->KeyCode), key->IsDown);
            }
            if (const auto* text = std::get_if<TextInputEvent>(&event))
            {
                return focus->OnText(static_cast<int>(text->CodePoint));
            }
        }
        return false;
    }
}
