#include "GameViewport.h"
#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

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

        // A handler can consume the event while destroying its own subtree.
        std::optional<SharedRef<Widget>> RouteButton(const SharedRef<Widget>& widget, const MouseButtonEvent& button)
        {
            if (!widget->ContainsPoint(static_cast<float>(button.X), static_cast<float>(button.Y)))
            {
                return std::nullopt;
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
            if (!widget)
            {
                return std::nullopt;
            }
            const auto local = widget->GetGeometry().RootToLocal(SlatePoint
            {
                static_cast<float>(button.X), static_cast<float>(button.Y),
            });
            if (widget->OnPointerButton(static_cast<int>(button.Button), local.X, local.Y, button.IsDown))
            {
                return widget;
            }
            return std::nullopt;
        }

        SharedPtr<Widget> RouteMove(const SharedRef<Widget>& widget, const MouseMoveEvent& move)
        {
            if (!widget->ContainsPoint(static_cast<float>(move.X), static_cast<float>(move.Y)))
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
                    if (auto handled = RouteMove(it->AsRef(), move))
                    {
                        return handled;
                    }
                }
            }
            const auto local = widget->GetGeometry().RootToLocal(SlatePoint
            {
                static_cast<float>(move.X), static_cast<float>(move.Y),
            });
            if (widget->OnPointerMove(local.X, local.Y))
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

    void GameViewport::ArrangeViewport(const SlateGeometry& geometry, SlatePoint layoutOrigin)
    {
        if (GetGeometry() != geometry)
        {
            CancelInput();
        }
        ArrangeGeometry(geometry, layoutOrigin);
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
        SlatePaintContext context(draws, GetGeometry().GetVisibleBounds());
        AppendViewportDraws(context);
    }

    bool GameViewport::HasPendingViewportPaint() const noexcept
    {
        if (m_paintedChildCount != GetChildCount() || HasPendingLayout())
        {
            return true;
        }
        for (const auto& layer : m_layers)
        {
            if (auto widget = layer.Content.Lock(); widget && widget->GetParent() == this && widget->HasPendingPaint())
            {
                return true;
            }
        }
        return false;
    }

    void GameViewport::AppendViewportDraws(SlatePaintContext& context)
    {
        const auto layers = m_layers;
        for (const auto& layer : layers)
        {
            if (auto widget = layer.Content.Lock(); widget && widget->GetParent() == this)
            {
                widget->PaintTree(context);
            }
        }
        m_paintedChildCount = GetChildCount();
    }

    bool GameViewport::IsKeyDown(Key key) const noexcept
    {
        return m_gameplayKeyboard.IsDown(key);
    }

    bool GameViewport::IsMouseButtonDown(MouseButton button) const noexcept
    {
        const auto index = static_cast<std::size_t>(button);
        return index < m_gameplayMouseButtons.size() && m_gameplayMouseButtons[index].IsDown;
    }

    bool GameViewport::WasMouseButtonPressed(MouseButton button) const noexcept
    {
        const auto index = static_cast<std::size_t>(button);
        return index < m_gameplayMouseButtons.size() && m_gameplayMouseButtons[index].WasPressed;
    }

    bool GameViewport::WasMouseButtonReleased(MouseButton button) const noexcept
    {
        const auto index = static_cast<std::size_t>(button);
        return index < m_gameplayMouseButtons.size() && m_gameplayMouseButtons[index].WasReleased;
    }

    bool GameViewport::IsLetterKeyDown(int letter) const noexcept
    {
        static_assert(static_cast<int>(Key::Z) - static_cast<int>(Key::A) == 'Z' - 'A');
        return letter >= 'A' && letter <= 'Z' &&
            IsKeyDown(static_cast<Key>(static_cast<int>(Key::A) + letter - 'A'));
    }

    void GameViewport::SetMouseLookEnabled(bool enabled) noexcept
    {
        SetMouseLookMode(enabled ? MouseLookMode::RightButtonDrag : MouseLookMode::Disabled);
    }

    void GameViewport::SetMouseLookMode(MouseLookMode mode) noexcept
    {
        if (m_mouseLookMode != mode)
        {
            CancelMouseLook();
            m_mouseLookMode = mode;
        }
    }

    Vector2f GameViewport::ConsumeMouseLookDelta() noexcept
    {
        return std::exchange(m_mouseLookDelta, Vector2f());
    }

    float GameViewport::ConsumeMouseLookWheelDelta() noexcept
    {
        return std::exchange(m_mouseLookWheelDelta, 0.0f);
    }

    std::optional<MouseMoveEvent> GameViewport::GetMouseLookAnchor() const noexcept
    {
        return m_mouseLookAnchor;
    }

    std::optional<MouseMoveEvent> GameViewport::GetMouseLookCapturePoint() const noexcept
    {
        return m_mouseLookMode == MouseLookMode::ClickToCapture ? m_mouseLookAnchor : std::nullopt;
    }

    void GameViewport::SetGameplayKeyboard(const KeyboardState& keyboard) noexcept
    {
        m_gameplayKeyboard = keyboard;
    }

    void GameViewport::RouteGameplayKey(const KeyEvent& key, bool consumedByUi) noexcept
    {
        if (!key.IsDown || consumedByUi)
        {
            m_gameplayKeyboard.SetDown(key.KeyCode, false);
        }
        else if (!key.IsRepeat && (!key.HasShortcutModifier ||
            key.KeyCode == Key::LeftControl || key.KeyCode == Key::RightControl))
        {
            m_gameplayKeyboard.SetDown(key.KeyCode, true);
        }
    }

    void GameViewport::ClearGameplayKeyboard() noexcept
    {
        m_gameplayKeyboard.Clear();
    }

    void GameViewport::ReleaseGameplayMouseButton(MouseButton button) noexcept
    {
        const auto index = static_cast<std::size_t>(button);
        if (index < m_gameplayMouseButtons.size())
        {
            auto& state = m_gameplayMouseButtons[index];
            state.HasPendingRelease |= std::exchange(state.IsDown, false);
            state.SawDownInBatch = false;
        }
    }

    void GameViewport::AdvanceGameplayInputFrame() noexcept
    {
        for (auto& state : m_gameplayMouseButtons)
        {
            state.WasPressed = std::exchange(state.HasPendingPress, false);
            state.WasReleased = std::exchange(state.HasPendingRelease, false);
            // Desktop platforms report new button transitions after focus or capture changes.
            state.SawDownInBatch = state.IsDown;
        }
    }

    void GameViewport::ClearGameplayMouseButtons() noexcept
    {
        for (auto& state : m_gameplayMouseButtons)
        {
            state = GameplayMouseButton
            {
                .SawDownInBatch = state.SawDownInBatch,
            };
        }
    }

    void GameViewport::CancelInput()
    {
        m_pointerPosition.reset();
        CancelMouseLook();
        CancelWidgetInput();
    }

    void GameViewport::CancelMouseLook() noexcept
    {
        m_mouseLookAnchor.reset();
        m_mouseLookDelta = Vector2f();
        m_mouseLookWheelDelta = 0.0f;
        ClearGameplayMouseButtons();
    }

    void GameViewport::CancelWidgetInput()
    {
        auto capture = m_capture.Lock();
        auto focus = m_focus.Lock();
        auto hover = m_hover.Lock();
        m_capture.Reset();
        m_focus.Reset();
        m_hover.Reset();
        if (capture)
        {
            capture->OnInputCanceled();
        }
        if (focus && focus != capture)
        {
            focus->OnInputCanceled();
        }
        if (hover && hover != capture && hover != focus)
        {
            hover->OnInputCanceled();
        }
    }

    bool GameViewport::RouteInput(const PlatformEvent& event, bool isGameplayMouseBlocked)
    {
        const auto lifetime = BorrowLifetime();
        if (const auto* focus = std::get_if<FocusEvent>(&event); (focus && !focus->IsFocused) ||
            std::holds_alternative<WindowResizeEvent>(event))
        {
            CancelInput();
            return false;
        }

        const auto* button = std::get_if<MouseButtonEvent>(&event);
        if (!button)
        {
            return RouteUiInput(event);
        }
        if (button->IsCanceled)
        {
            CancelInput();
            return true;
        }
        if (!button->IsDown)
        {
            ReleaseGameplayMouseButton(button->Button);
            return RouteUiInput(event);
        }

        const auto index = static_cast<std::size_t>(button->Button);
        if (index >= m_gameplayMouseButtons.size())
        {
            return RouteUiInput(event);
        }
        auto& state = m_gameplayMouseButtons[index];
        // Suppress a repeated down even if input was canceled earlier in this batch.
        const bool isNewPress = !std::exchange(state.SawDownInBatch, true) && !state.IsDown;
        const bool handled = RouteUiInput(event);
        if (isNewPress && !handled && !isGameplayMouseBlocked &&
            (m_mouseLookAnchor || ContainsPoint(static_cast<float>(button->X), static_cast<float>(button->Y))))
        {
            state.IsDown = true;
            state.HasPendingPress = true;
        }
        return handled;
    }

    bool GameViewport::RouteUiInput(const PlatformEvent& event)
    {
        const auto capture = m_capture.Lock();
        const auto focusOwner = m_focus.Lock();
        if ((capture && !IsAttachedTo(*capture, *this)) ||
            (focusOwner && !IsAttachedTo(*focusOwner, *this)))
        {
            CancelInput();
        }
        const auto* button = std::get_if<MouseButtonEvent>(&event);
        const auto* move = std::get_if<MouseMoveEvent>(&event);
        const auto* wheel = std::get_if<MouseWheelEvent>(&event);
        if (m_mouseLookAnchor)
        {
            if (const auto* delta = std::get_if<MouseDeltaEvent>(&event))
            {
                m_mouseLookDelta += Vector2f(delta->X, delta->Y) / GetGeometry().Scale;
                return true;
            }
            if (button)
            {
                if (m_mouseLookMode != MouseLookMode::RightButtonDrag || button->Button != MouseButton::Right)
                {
                    return false;
                }
                if (!button->IsDown)
                {
                    m_mouseLookAnchor.reset();
                    ClearGameplayMouseButtons();
                }
                return true;
            }
            if (const auto* key = std::get_if<KeyEvent>(&event); key && key->IsDown && key->KeyCode == Key::Escape)
            {
                CancelInput();
                return true;
            }
            if (wheel)
            {
                if (m_mouseLookMode == MouseLookMode::ClickToCapture)
                {
                    m_mouseLookWheelDelta += wheel->Vertical;
                }
                return true;
            }
            if (move)
            {
                return true;
            }
        }
        if ((button || move || wheel) && HasPendingLayout())
        {
            Arrange(GetBounds());
        }
        if (button)
        {
            m_pointerPosition = MouseMoveEvent
            {
                button->X, button->Y,
            };
            if (auto captured = m_capture.Lock())
            {
                const auto local = captured->GetGeometry().RootToLocal(SlatePoint
                {
                    static_cast<float>(button->X), static_cast<float>(button->Y),
                });
                if (!button->IsDown && button->Button == m_captureButton)
                {
                    m_capture.Reset();
                }
                captured->OnPointerButton(static_cast<int>(button->Button),
                    local.X, local.Y, button->IsDown);
                return true;
            }
            if (!ContainsPoint(static_cast<float>(button->X), static_cast<float>(button->Y)))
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
                        if (!*handled || !IsAttachedTo(**handled, *this))
                        {
                            return true;
                        }
                        m_focus = *handled;
                        if (button->IsDown)
                        {
                            m_capture = *handled;
                            m_captureButton = button->Button;
                        }
                        return true;
                    }
                }
            }
            CancelWidgetInput();
            if (button->IsDown &&
                ((m_mouseLookMode == MouseLookMode::RightButtonDrag && button->Button == MouseButton::Right) ||
                    (m_mouseLookMode == MouseLookMode::ClickToCapture && button->Button == MouseButton::Left)))
            {
                m_mouseLookAnchor = MouseMoveEvent{button->X, button->Y};
                return true;
            }
        }
        if (move)
        {
            m_pointerPosition = *move;
            if (auto captured = m_capture.Lock())
            {
                const auto local = captured->GetGeometry().RootToLocal(SlatePoint
                {
                    static_cast<float>(move->X), static_cast<float>(move->Y),
                });
                captured->OnPointerMove(local.X, local.Y);
                return true;
            }
            SharedPtr<Widget> hovered;
            const auto layers = m_layers;
            for (auto it = layers.rbegin(); it != layers.rend(); ++it)
            {
                if (auto widget = it->Content.Lock(); widget && widget->GetParent() == this)
                {
                    hovered = RouteMove(widget.AsRef(), *move);
                    if (hovered)
                    {
                        break;
                    }
                }
            }
            auto previous = m_hover.Lock();
            m_hover = hovered;
            if (previous && previous != hovered)
            {
                previous->OnInputCanceled();
            }
            return static_cast<bool>(hovered);
        }
        if (wheel)
        {
            if (wheel->Position)
            {
                m_pointerPosition = wheel->Position;
            }
            if (!m_pointerPosition)
            {
                return false;
            }

            const SlatePoint position
            {
                static_cast<float>(m_pointerPosition->X), static_cast<float>(m_pointerPosition->Y),
            };
            if (!ContainsPoint(position.X, position.Y))
            {
                return false;
            }

            const auto layers = m_layers;
            for (auto it = layers.rbegin(); it != layers.rend(); ++it)
            {
                auto widget = it->Content.Lock();
                if (widget && widget->GetParent() == this &&
                    Widget::RoutePointerWheel(widget.AsRef(), position, wheel->Horizontal, wheel->Vertical, wheel->IsPrecise))
                {
                    return true;
                }
            }
            return false;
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
