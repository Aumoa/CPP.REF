#pragma once

#include "KeyboardState.h"
#include <cstdint>
#include <variant>

namespace libe
{
    enum class MouseButton
    {
        Left,
        Right,
        Middle,
        X1,
        X2,
        Count,
    };

    struct KeyEvent
    {
        Key KeyCode = Key::Count;
        bool IsDown = false;
        bool IsRepeat = false;
    };

    // Unicode scalar value, not an IME composition update.
    struct TextInputEvent
    {
        char32_t CodePoint = 0;
    };

    struct MouseMoveEvent
    {
        int32_t X = 0;
        int32_t Y = 0;
    };

    struct MouseButtonEvent
    {
        MouseButton Button = MouseButton::Count;
        bool IsDown = false;
        int32_t X = 0;
        int32_t Y = 0;
        bool IsCanceled = false;
    };

    struct MouseWheelEvent
    {
        float Horizontal = 0.0f;
        float Vertical = 0.0f;
    };

    struct FocusEvent
    {
        bool IsFocused = false;
    };

    struct WindowResizeEvent
    {
        uint32_t Width = 0;
        uint32_t Height = 0;
    };

    struct WindowCloseEvent
    {
    };

    using PlatformEvent = std::variant<KeyEvent, TextInputEvent, MouseMoveEvent, MouseButtonEvent,
        MouseWheelEvent, FocusEvent, WindowResizeEvent, WindowCloseEvent>;
}
