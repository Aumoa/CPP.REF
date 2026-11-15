#pragma once

#include <array>
#include <cstddef>

namespace libe
{
    // Logical controls used by the bootstrap camera; text input is separate.
    enum class Key
    {
        W,
        A,
        S,
        D,
        Q,
        E,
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
