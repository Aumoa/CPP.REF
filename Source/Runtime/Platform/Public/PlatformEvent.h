#pragma once

#include "KeyboardState.h"
#include <cstdint>
#include <optional>
#include <string>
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
        bool HasShortcutModifier = false;
    };

    // Unicode scalar value, not an IME composition update.
    struct TextInputEvent
    {
        char32_t CodePoint = 0;
    };

    // Temporary composition preview. An empty string clears it; commits arrive as TextInputEvent.
    struct TextCompositionEvent
    {
        std::u16string Text;
    };

    struct MouseMoveEvent
    {
        int32_t X = 0;
        int32_t Y = 0;
    };

    // Relative movement in client backing pixels while the platform has locked the pointer.
    struct MouseDeltaEvent
    {
        float X = 0.0f;
        float Y = 0.0f;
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
        // Positive horizontal moves right; positive vertical moves up.
        float Horizontal = 0.0f;
        float Vertical = 0.0f;
        std::optional<MouseMoveEvent> Position = std::nullopt;
        // A precise delta is a logical distance. Other deltas are fractions of a wheel step.
        bool IsPrecise = false;
    };

    struct FocusEvent
    {
        bool IsFocused = false;
    };

    enum class TouchPhase
    {
        Began,
        Moved,
        Ended,
        Canceled,
    };

    // Id is stable for one contact. Coordinates are drawable pixels from the top left.
    struct TouchEvent
    {
        uint32_t Id;
        TouchPhase Phase;
        float X;
        float Y;
    };

    struct WindowResizeEvent
    {
        uint32_t Width = 0;
        uint32_t Height = 0;
    };

    struct WindowCloseEvent
    {
    };

    struct MenuCommandEvent
    {
        uint16_t Command;
    };

    using PlatformEvent = std::variant<KeyEvent, TextInputEvent, TextCompositionEvent, MouseMoveEvent, MouseButtonEvent,
        MouseWheelEvent, MouseDeltaEvent, FocusEvent, WindowResizeEvent, WindowCloseEvent, MenuCommandEvent>;
}
