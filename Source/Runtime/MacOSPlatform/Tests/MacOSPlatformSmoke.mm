#include "PlatformApplication.h"
#include "PlatformProcess.h"

#import <Cocoa/Cocoa.h>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <variant>

int main()
{
    @autoreleasepool
    {
        libe::PlatformApplication app;
        assert(!app.PollEvents());
        assert(!libe::PlatformProcess::GetExecutablePath().empty());
        app.OpenWindow({.Title = "libe macOS Platform Smoke", .Width = 640, .Height = 480});
        auto surface = app.GetWindowSurface();
        assert(surface.System == libe::WindowSystem::Cocoa);
        assert(surface.WindowHandle != 0 && surface.Width > 0 && surface.Height > 0);
        NSView* view = reinterpret_cast<NSView*>(surface.WindowHandle);
        NSWindow* window = [view window];
        assert(window != nil && [window isVisible]);
        app.PollEvents();
        app.TakeEvents();

        [window setContentSize:NSMakeSize(800, 600)];
        app.PollEvents();
        bool resized = false;
        for (const auto& event : app.TakeEvents())
        {
            resized |= std::holds_alternative<libe::WindowResizeEvent>(event);
        }
        assert(resized);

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
        assert(keySeen && textSeen);

        NSEvent* keyUp = [NSEvent keyEventWithType:NSEventTypeKeyUp location:NSZeroPoint modifierFlags:0
            timestamp:0 windowNumber:[window windowNumber] context:nil characters:@"a"
            charactersIgnoringModifiers:@"a" isARepeat:NO keyCode:0];
        [NSApp postEvent:keyUp atStart:NO];
        NSEvent* mouse = [NSEvent mouseEventWithType:NSEventTypeLeftMouseDown location:NSMakePoint(40, 50)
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
                mousePressed |= value->Button == libe::MouseButton::Left && value->IsDown;
            }
        }
        assert(keyReleased && mousePressed);

        [(id<NSTextInputClient>)view insertText:@"\U0001F600" replacementRange:NSMakeRange(NSNotFound, 0)];
        const auto queuedStart = std::chrono::steady_clock::now();
        assert(app.WaitForEvents());
        assert(std::chrono::steady_clock::now() - queuedStart < std::chrono::seconds(1));
        bool supplementaryText = false;
        for (const auto& event : app.TakeEvents())
        {
            if (const auto* value = std::get_if<libe::TextInputEvent>(&event))
            {
                supplementaryText |= value->CodePoint == U'\U0001F600';
            }
        }
        assert(supplementaryText);

        std::puts("WINDOW_READY");
        std::fflush(stdout);
        const auto start = std::chrono::steady_clock::now();
        [NSTimer scheduledTimerWithTimeInterval:3.0 repeats:NO block:^(NSTimer*)
        {
            [window performClose:nil];
            NSEvent* wake = [NSEvent otherEventWithType:NSEventTypeApplicationDefined location:NSZeroPoint
                modifierFlags:0 timestamp:0 windowNumber:[window windowNumber] context:nil subtype:0 data1:0 data2:0];
            [NSApp postEvent:wake atStart:NO];
        }];
        while (app.WaitForEvents())
        {
        }
        assert(std::chrono::steady_clock::now() - start >= std::chrono::seconds(2));
        bool closed = false;
        for (const auto& event : app.TakeEvents())
        {
            closed |= std::holds_alternative<libe::WindowCloseEvent>(event);
        }
        assert(closed);
        app.CloseWindow();
        assert(!app.PollEvents());
        app.OpenWindow({.Title = "libe reopen", .Width = 320, .Height = 240});
        assert(app.GetWindowSurface().WindowHandle != 0);
        app.CloseWindow();
        std::puts("PLATFORM_SMOKE_PASS");
    }
}
