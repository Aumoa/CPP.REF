#include "InputRouter.h"

#include <array>
#include <iostream>
#include <stdexcept>

namespace
{
    void Require(bool condition, const char* message)
    {
        if (!condition)
        {
            throw std::runtime_error(message);
        }
    }
}

#if defined(LIBE_TEST_SUITE)
int RunInputTests()
#else
int main()
#endif
{
    try
    {
        using namespace libe;
        InputState input;
        const std::array<PlatformEvent, 9> events
        {
            FocusEvent
            {
                true,
            },
            KeyEvent
            {
                Key::W, true, false,
            },
            KeyEvent
            {
                Key::W, false, false,
            },
            KeyEvent
            {
                Key::A, true, false,
            },
            TextInputEvent
            {
                U'\uD55C',
            },
            MouseMoveEvent
            {
                10, 20,
            },
            MouseMoveEvent
            {
                15, 17,
            },
            MouseButtonEvent
            {
                MouseButton::Left, true,
            },
            MouseWheelEvent
            {
                1.0f, -2.0f,
            },
        };
        input.BeginFrame();
        input.Apply(events);
        Require(input.WasPressed(Key::W) && input.WasReleased(Key::W) && !input.GetKeyboard().IsDown(Key::W),
            "Same-frame key press and release must remain observable.");
        Require(input.GetKeyboard().IsDown(Key::A) && input.IsFocused(), "Held keys and focus persist.");
        Require(input.GetMouseDeltaX() == 5 && input.GetMouseDeltaY() == -3 && input.IsMouseDown(MouseButton::Left) &&
            input.WasMousePressed(MouseButton::Left) && input.GetWheelX() == 1 && input.GetWheelY() == -2,
            "Pointer changes accumulate in the frame.");
        Require(std::get<TextInputEvent>(events[4]).CodePoint == U'\uD55C', "Text is separate Unicode data.");

        InputRouter router;
        auto routed = router.Route(input, InputCapture
        {
            true, true,
        });
        Require(!routed.Keyboard.IsDown(Key::A) && !routed.MouseAvailable, "Capture blocks gameplay input.");
        input.BeginFrame();
        routed = router.Route(input, InputCapture());
        Require(!routed.Keyboard.IsDown(Key::A) && !routed.MouseAvailable,
            "Held captured inputs stay blocked after capture ends.");
        Require(!input.WasPressed(Key::W) && input.GetMouseDeltaX() == 0 && input.GetWheelY() == 0,
            "Transient frame values reset without losing held state.");

        const std::array<PlatformEvent, 2> released
        {
            KeyEvent
            {
                Key::A, false, false,
            },
            MouseButtonEvent
            {
                MouseButton::Left, false,
            },
        };
        input.Apply(released);
        router.Route(input, InputCapture());
        input.BeginFrame();
        const std::array<PlatformEvent, 2> pressed
        {
            KeyEvent
            {
                Key::A, true, false,
            },
            MouseButtonEvent
            {
                MouseButton::Left, true,
            },
        };
        input.Apply(pressed);
        routed = router.Route(input, InputCapture());
        Require(routed.Keyboard.IsDown(Key::A) && routed.MouseAvailable, "Inputs work again after release and re-press.");

        input.BeginFrame();
        const std::array<PlatformEvent, 1> escape
        {
            KeyEvent{Key::Escape, true},
        };
        input.Apply(escape);
        routed = router.Route(input, InputCapture(), Key::Escape);
        Require(routed.Keyboard.IsDown(Key::A) && !routed.Keyboard.IsDown(Key::Escape),
            "Consuming Escape must preserve other held keys.");

        input.BeginFrame();
        const std::array<PlatformEvent, 1> focusLost
        {
            FocusEvent
            {
                false,
            },
        };
        input.Apply(focusLost);
        Require(!input.IsFocused() && !input.GetKeyboard().IsDown(Key::A) && input.WasReleased(Key::A) &&
            !input.IsMouseDown(MouseButton::Left) && input.WasMouseReleased(MouseButton::Left),
            "Focus loss clears held inputs and records releases.");
        std::cout << "Input checks passed.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
