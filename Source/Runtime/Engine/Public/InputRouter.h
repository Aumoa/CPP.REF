#pragma once

#include "InputState.h"
#include <array>

namespace libe
{
    struct InputCapture
    {
        bool Keyboard = false;
        bool Mouse = false;
    };

    struct RoutedInput
    {
        KeyboardState Keyboard;
        bool MouseAvailable = false;
    };

    // Controls claimed by another consumer stay suppressed until released.
    class InputRouter final
    {
    public:
        RoutedInput Route(const InputState& state, InputCapture capture, Key consumedKey = Key::Count) noexcept
        {
            RoutedInput result;
            for (std::size_t index = 0; index < m_blockedKeys.size(); ++index)
            {
                const auto key = static_cast<Key>(index);
                const bool down = state.GetKeyboard().IsDown(key);
                if (!down || state.WasReleased(key))
                {
                    m_blockedKeys[index] = false;
                }
                const bool captured = capture.Keyboard || key == consumedKey;
                if (down && captured)
                {
                    m_blockedKeys[index] = true;
                }

                result.Keyboard.SetDown(key, down && !captured && !m_blockedKeys[index]);
            }

            bool mouseBlocked = false;
            for (std::size_t index = 0; index < m_blockedButtons.size(); ++index)
            {
                const bool down = state.IsMouseDown(static_cast<MouseButton>(index));
                if (!down || state.WasMouseReleased(static_cast<MouseButton>(index)))
                {
                    m_blockedButtons[index] = false;
                }
                if (down && capture.Mouse)
                {
                    m_blockedButtons[index] = true;
                }

                mouseBlocked |= m_blockedButtons[index];
            }

            result.MouseAvailable = !capture.Mouse && !mouseBlocked;
            return result;
        }

    private:
        std::array<bool, static_cast<std::size_t>(Key::Count)> m_blockedKeys =
        {
        };
        std::array<bool, static_cast<std::size_t>(MouseButton::Count)> m_blockedButtons =
        {
        };
    };
}
