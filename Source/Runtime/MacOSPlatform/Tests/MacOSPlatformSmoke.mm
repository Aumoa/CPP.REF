#include "PlatformApplication.h"
#include "PlatformProcess.h"

#import <Cocoa/Cocoa.h>
#include <stdexcept>
#include <chrono>
#include <cstdio>
#include <cmath>
#include <variant>

namespace
{
    void Require(bool condition)
    {
        if (!condition)
        {
            throw std::runtime_error("Test assertion failed.");
        }
    }
}

int main()
{
    @autoreleasepool
    {
        libe::PlatformApplication app;
        Require(!app.PollEvents());
        Require(!libe::PlatformProcess::GetExecutablePath().empty());
        app.OpenWindow({.Title = "libe macOS Platform Smoke", .Width = 640, .Height = 480});
        auto surface = app.GetWindowSurface();
        Require(surface.System == libe::WindowSystem::Cocoa);
        Require(surface.WindowHandle != 0 && surface.Width > 0 && surface.Height > 0);
        NSView* view = reinterpret_cast<NSView*>(surface.WindowHandle);
        NSWindow* window = [view window];
        Require(window != nil && [window isVisible]);
        app.PollEvents();
        app.TakeEvents();

        [window setContentSize:NSMakeSize(800, 600)];
        app.PollEvents();
        bool resized = false;
        for (const auto& event : app.TakeEvents())
        {
            resized |= std::holds_alternative<libe::WindowResizeEvent>(event);
        }
        Require(resized);

        NSEvent* key = [NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:0
            timestamp:0 windowNumber:[window windowNumber] context:nil characters:@"a"
            charactersIgnoringModifiers:@"a" isARepeat:NO keyCode:0];
        [NSApp postEvent:key atStart:NO];
        app.PollEvents();
        bool keySeen = false;
        bool textSeen = false;
        for (const auto& event : app.TakeEvents())
        {
            if (const auto* value = std::get_if<libe::KeyEvent>(&event))
            {
                keySeen |= value->KeyCode == libe::Key::A && value->IsDown;
            }
            if (const auto* value = std::get_if<libe::TextInputEvent>(&event))
            {
                textSeen |= value->CodePoint == U'a';
            }
        }
        Require(keySeen && textSeen);

        NSEvent* keyUp = [NSEvent keyEventWithType:NSEventTypeKeyUp location:NSZeroPoint modifierFlags:0
            timestamp:0 windowNumber:[window windowNumber] context:nil characters:@"a"
            charactersIgnoringModifiers:@"a" isARepeat:NO keyCode:0];
        [NSApp postEvent:keyUp atStart:NO];
        const auto scale = window.backingScaleFactor;
        const NSPoint mouseLocation = [view convertPoint:NSMakePoint(40, 50) toView:nil];
        NSEvent* mouse = [NSEvent mouseEventWithType:NSEventTypeLeftMouseDown location:mouseLocation
            modifierFlags:0 timestamp:0 windowNumber:[window windowNumber] context:nil eventNumber:1 clickCount:1 pressure:1];
        [view mouseDown:mouse];
        app.PollEvents();
        bool keyReleased = false;
        bool mousePressed = false;
        for (const auto& event : app.TakeEvents())
        {
            if (const auto* value = std::get_if<libe::KeyEvent>(&event))
            {
                keyReleased |= value->KeyCode == libe::Key::A && !value->IsDown;
            }
            if (const auto* value = std::get_if<libe::MouseButtonEvent>(&event))
            {
                mousePressed |= value->Button == libe::MouseButton::Left && value->IsDown &&
                    value->X == static_cast<int32_t>(40 * scale) &&
                    value->Y == static_cast<int32_t>(50 * scale);
            }
        }
        Require(keyReleased && mousePressed);

        const libe::WindowPoint client{40 * scale, 50 * scale};
        const auto screen = app.ToScreen(client);
        const auto cocoaScreen = [window convertPointToScreen:mouseLocation];
        Require(std::abs(screen.X - cocoaScreen.x) < 0.01 && std::abs(screen.Y - cocoaScreen.y) < 0.01);
        const auto restored = app.FromScreen(screen);
        Require(std::abs(restored.X - client.X) < 0.01 && std::abs(restored.Y - client.Y) < 0.01);

        [(id<NSTextInputClient>)view insertText:@"\U0001F600" replacementRange:NSMakeRange(NSNotFound, 0)];
        const auto queuedStart = std::chrono::steady_clock::now();
        Require(app.WaitForEvents());
        Require(std::chrono::steady_clock::now() - queuedStart < std::chrono::seconds(1));
        bool supplementaryText = false;
        for (const auto& event : app.TakeEvents())
        {
            if (const auto* value = std::get_if<libe::TextInputEvent>(&event))
            {
                supplementaryText |= value->CodePoint == U'\U0001F600';
            }
        }
        Require(supplementaryText);

        app.SetTextInputArea(libe::TextInputArea{12, 34});
        auto* textClient = (id<NSTextInputClient>)view;
        [textClient setMarkedText:@"한" selectedRange:NSMakeRange(1, 0) replacementRange:NSMakeRange(NSNotFound, 0)];
        [textClient insertText:@"한" replacementRange:NSMakeRange(NSNotFound, 0)];
        const auto composition = app.TakeEvents();
        Require(composition.size() == 3);
        Require(std::get<libe::TextCompositionEvent>(composition[0]).Text == u"한");
        Require(std::get<libe::TextInputEvent>(composition[1]).CodePoint == U'한');
        Require(std::get<libe::TextCompositionEvent>(composition[2]).Text.empty());
        app.SetTextInputArea(std::nullopt);

        std::puts("WINDOW_READY");
        std::fflush(stdout);
        const auto start = std::chrono::steady_clock::now();
        [NSTimer scheduledTimerWithTimeInterval:3.0 repeats:NO block:^(NSTimer*)
        {
            [window performClose:nil];
        }];
        while (app.WaitForEvents())
        {
        }
        Require(std::chrono::steady_clock::now() - start >= std::chrono::seconds(2));
        bool closed = false;
        for (const auto& event : app.TakeEvents())
        {
            closed |= std::holds_alternative<libe::WindowCloseEvent>(event);
        }
        Require(closed);
        app.CloseWindow();
        Require(!app.PollEvents());
        app.OpenWindow({.Title = "libe reopen", .Width = 320, .Height = 240});
        Require(app.GetWindowSurface().WindowHandle != 0);
        app.CloseWindow();
        std::puts("PLATFORM_SMOKE_PASS");
    }
}
