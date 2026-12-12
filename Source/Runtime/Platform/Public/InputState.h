#pragma once

#include "PlatformEvent.h"
#include <array>
#include <span>

namespace libe
{
    // State persists between frames; edge flags and movement are reset at BeginFrame.
    class InputState final
    {
    public:
        void BeginFrame() noexcept
        {
            m_pressed.fill(false);
            m_released.fill(false);
            m_mousePressed.fill(false);
            m_mouseReleased.fill(false);
            m_deltaX = 0;
            m_deltaY = 0;
            m_wheelX = 0.0f;
            m_wheelY = 0.0f;
        }

        void Apply(std::span<const PlatformEvent> events) noexcept
        {
            for (const auto& event : events)
            {
                if (const auto* key = std::get_if<KeyEvent>(&event))
                {
                    const auto index = static_cast<std::size_t>(key->KeyCode);
                    if (index < m_pressed.size())
                    {
                        const bool wasDown = m_keyboard.IsDown(key->KeyCode);
                        // A repeat after focus loss cannot restore a released gameplay key.
                        if (key->IsDown && key->IsRepeat && !wasDown)
                        {
                            continue;
                        }
                        m_pressed[index] |= key->IsDown && !wasDown;
                        m_released[index] |= !key->IsDown && wasDown;
                        m_keyboard.SetDown(key->KeyCode, key->IsDown);
                    }
                }
                else if (const auto* button = std::get_if<MouseButtonEvent>(&event))
                {
                    const auto index = static_cast<std::size_t>(button->Button);
                    if (index < m_mouseDown.size())
                    {
                        m_mousePressed[index] |= button->IsDown && !m_mouseDown[index];
                        m_mouseReleased[index] |= !button->IsDown && m_mouseDown[index];
                        m_mouseDown[index] = button->IsDown;
                    }
                }
                else if (const auto* move = std::get_if<MouseMoveEvent>(&event))
                {
                    if (m_hasPosition)
                    {
                        m_deltaX += move->X - m_x;
                        m_deltaY += move->Y - m_y;
                    }

                    m_x = move->X;
                    m_y = move->Y;
                    m_hasPosition = true;
                }
                else if (const auto* wheel = std::get_if<MouseWheelEvent>(&event))
                {
                    m_wheelX += wheel->Horizontal;
                    m_wheelY += wheel->Vertical;
                }
                else if (const auto* focus = std::get_if<FocusEvent>(&event))
                {
                    m_isFocused = focus->IsFocused;
                    if (!focus->IsFocused)
                    {
                        for (std::size_t index = 0; index < m_pressed.size(); ++index)
                        {
                            const auto code = static_cast<Key>(index);
                            m_released[index] |= m_keyboard.IsDown(code);
                        }

                        for (std::size_t index = 0; index < m_mouseDown.size(); ++index)
                        {
                            m_mouseReleased[index] |= m_mouseDown[index];
                        }

                        m_keyboard.Clear();
                        m_mouseDown.fill(false);
                        m_hasPosition = false;
                    }
                }
            }
        }

        const KeyboardState& GetKeyboard() const noexcept
        {
            return m_keyboard;
        }
        bool WasPressed(Key key) const noexcept
        {
            return GetFlag(m_pressed, static_cast<std::size_t>(key));
        }
        bool WasReleased(Key key) const noexcept
        {
            return GetFlag(m_released, static_cast<std::size_t>(key));
        }
        bool IsMouseDown(MouseButton button) const noexcept
        {
            return GetFlag(m_mouseDown, static_cast<std::size_t>(button));
        }
        bool WasMousePressed(MouseButton button) const noexcept
        {
            return GetFlag(m_mousePressed, static_cast<std::size_t>(button));
        }
        bool WasMouseReleased(MouseButton button) const noexcept
        {
            return GetFlag(m_mouseReleased, static_cast<std::size_t>(button));
        }
        int32_t GetMouseX() const noexcept
        {
            return m_x;
        }
        int32_t GetMouseY() const noexcept
        {
            return m_y;
        }
        int32_t GetMouseDeltaX() const noexcept
        {
            return m_deltaX;
        }
        int32_t GetMouseDeltaY() const noexcept
        {
            return m_deltaY;
        }
        float GetWheelX() const noexcept
        {
            return m_wheelX;
        }
        float GetWheelY() const noexcept
        {
            return m_wheelY;
        }
        bool IsFocused() const noexcept
        {
            return m_isFocused;
        }

    private:
        template<std::size_t Size>
        static bool GetFlag(const std::array<bool, Size>& flags, std::size_t index) noexcept
        {
            return index < Size && flags[index];
        }

        KeyboardState m_keyboard;
        std::array<bool, static_cast<std::size_t>(Key::Count)> m_pressed =
        {
        };
        std::array<bool, static_cast<std::size_t>(Key::Count)> m_released =
        {
        };
        std::array<bool, static_cast<std::size_t>(MouseButton::Count)> m_mouseDown =
        {
        };
        std::array<bool, static_cast<std::size_t>(MouseButton::Count)> m_mousePressed =
        {
        };
        std::array<bool, static_cast<std::size_t>(MouseButton::Count)> m_mouseReleased =
        {
        };
        int32_t m_x = 0;
        int32_t m_y = 0;
        int32_t m_deltaX = 0;
        int32_t m_deltaY = 0;
        float m_wheelX = 0.0f;
        float m_wheelY = 0.0f;
        bool m_hasPosition = false;
        bool m_isFocused = false;
    };
}
