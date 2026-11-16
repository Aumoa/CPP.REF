#pragma once

#include <array>
#include <cstddef>

namespace libe
{
    // Logical keys; text input is separate.
    enum class Key
    {
        A,
        B,
        C,
        D,
        E,
        F,
        G,
        H,
        I,
        J,
        K,
        L,
        M,
        N,
        O,
        P,
        Q,
        R,
        S,
        T,
        U,
        V,
        W,
        X,
        Y,
        Z,
        Digit0,
        Digit1,
        Digit2,
        Digit3,
        Digit4,
        Digit5,
        Digit6,
        Digit7,
        Digit8,
        Digit9,
        Space,
        Enter,
        Escape,
        Tab,
        Backspace,
        Delete,
        Home,
        End,
        PageUp,
        PageDown,
        Insert,
        LeftShift,
        RightShift,
        LeftControl,
        RightControl,
        LeftAlt,
        RightAlt,
        F1,
        F2,
        F3,
        F4,
        F5,
        F6,
        F7,
        F8,
        F9,
        F10,
        F11,
        F12,
        Minus,
        Equals,
        LeftBracket,
        RightBracket,
        Backslash,
        Semicolon,
        Apostrophe,
        Comma,
        Period,
        Slash,
        Grave,
        Left,
        Right,
        Up,
        Down,
        Count,
    };

    class KeyboardState final
    {
    public:
        KeyboardState() noexcept : m_keys()
        {
        }

        bool IsDown(Key key) const noexcept
        {
            const auto index = static_cast<std::size_t>(key);
            return index < m_keys.size() && m_keys[index];
        }

        void SetDown(Key key, bool down) noexcept
        {
            const auto index = static_cast<std::size_t>(key);
            if (index < m_keys.size())
            {
                m_keys[index] = down;
            }
        }

        void Clear() noexcept
        {
            m_keys.fill(false);
        }

    private:
        std::array<bool, static_cast<std::size_t>(Key::Count)> m_keys;
    };
}
