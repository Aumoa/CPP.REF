#include "PlatformApplication.h"

#import <Cocoa/Cocoa.h>
#import <QuartzCore/CALayer.h>
#include <CoreGraphics/CoreGraphics.h>
#include <algorithm>
#include <cmath>
#include <exception>
#include <stdexcept>
#include <utility>

namespace
{
    libe::WindowGeometry GetFrameGeometry(NSWindow* window) noexcept
    {
        const auto frame = [window frame];
        return libe::WindowGeometry
        {
            .Position = libe::WindowPoint{NSMinX(frame), NSMaxY(frame)},
            .Width = static_cast<uint32_t>(std::round(frame.size.width)),
            .Height = static_cast<uint32_t>(std::round(frame.size.height)),
        };
    }

    struct WindowState
    {
        NSWindow* Window = nil;
        NSView* View = nil;
        id Delegate = nil;
        bool Closing = false;
        bool RedrawRequested = true;
        bool WaitingForEvent = false;
        bool MouseLook = false;
        bool WasZoomedBeforeFullScreen = false;
        libe::WindowGeometry NormalGeometry;
        libe::MouseCursor Cursor = libe::MouseCursor::Arrow;
        std::vector<libe::PlatformEvent> Events;
        libe::KeyboardState Keyboard;
        std::optional<libe::TextInputArea> InputArea;
        std::exception_ptr Error;

        void StopMouseLook() noexcept
        {
            if (std::exchange(MouseLook, false))
            {
                CGAssociateMouseAndMouseCursorPosition(true);
                [NSCursor unhide];
            }
        }

        template<typename T>
        void Push(T&& event) noexcept
        {
            if (Error)
            {
                return;
            }

            try
            {
                Events.emplace_back(std::forward<T>(event));
            }
            catch (...)
            {
                Error = std::current_exception();
            }

            // Native callbacks can enqueue engine events while nextEvent is running its run loop.
            // Wake that wait once, including when event allocation failed.
            if (std::exchange(WaitingForEvent, false))
            {
                NSEvent* wake = [NSEvent otherEventWithType:NSEventTypeApplicationDefined location:NSZeroPoint
                    modifierFlags:0 timestamp:0 windowNumber:0 context:nil subtype:0 data1:0 data2:0];
                [NSApp postEvent:wake atStart:NO];
            }
        }

        void RethrowError()
        {
            if (Error)
            {
                std::rethrow_exception(std::exchange(Error, nullptr));
            }
        }
    };

    NSCursor* GetCocoaCursor(libe::MouseCursor cursor) noexcept
    {
        if (cursor == libe::MouseCursor::Arrow)
        {
            return [NSCursor arrowCursor];
        }

        const bool horizontal = cursor == libe::MouseCursor::ResizeHorizontal;
        if (@available(macOS 15.0, *))
        {
            return horizontal ? [NSCursor columnResizeCursor] : [NSCursor rowResizeCursor];
        }
        return horizontal ? [NSCursor resizeLeftRightCursor] : [NSCursor resizeUpDownCursor];
    }

    libe::Key TranslateKey(NSEvent* event)
    {
        using libe::Key;
        switch ([event keyCode])
        {
        case 36: case 76: return Key::Enter;
        case 48: return Key::Tab;
        case 49: return Key::Space;
        case 51: return Key::Backspace;
        case 53: return Key::Escape;
        case 56: return Key::LeftShift;
        case 60: return Key::RightShift;
        case 59: return Key::LeftControl;
        case 62: return Key::RightControl;
        case 58: return Key::LeftAlt;
        case 61: return Key::RightAlt;
        case 117: return Key::Delete;
        case 115: return Key::Home;
        case 119: return Key::End;
        case 116: return Key::PageUp;
        case 121: return Key::PageDown;
        case 123: return Key::Left;
        case 124: return Key::Right;
        case 125: return Key::Down;
        case 126: return Key::Up;
        case 122: return Key::F1;
        case 120: return Key::F2;
        case 99: return Key::F3;
        case 118: return Key::F4;
        case 96: return Key::F5;
        case 97: return Key::F6;
        case 98: return Key::F7;
        case 100: return Key::F8;
        case 101: return Key::F9;
        case 109: return Key::F10;
        case 103: return Key::F11;
        case 111: return Key::F12;
        default: break;
        }

        NSString* characters = [event charactersIgnoringModifiers];
        if ([characters length] == 0)
        {
            return Key::Count;
        }

        const unichar value = [characters characterAtIndex:0];
        if (value >= 'a' && value <= 'z')
        {
            return static_cast<Key>(static_cast<int>(Key::A) + value - 'a');
        }
        if (value >= 'A' && value <= 'Z')
        {
            return static_cast<Key>(static_cast<int>(Key::A) + value - 'A');
        }
        if (value >= '0' && value <= '9')
        {
            return static_cast<Key>(static_cast<int>(Key::Digit0) + value - '0');
        }
        switch (value)
        {
        case '-': return Key::Minus;
        case '=': return Key::Equals;
        case '[': return Key::LeftBracket;
        case ']': return Key::RightBracket;
        case '\\': return Key::Backslash;
        case ';': return Key::Semicolon;
        case '\'': return Key::Apostrophe;
        case ',': return Key::Comma;
        case '.': return Key::Period;
        case '/': return Key::Slash;
        case '`': return Key::Grave;
        default: return Key::Count;
        }
    }

    void AppendText(WindowState* state, NSString* text)
    {
        for (NSUInteger i = 0; i < [text length]; ++i)
        {
            char32_t code = [text characterAtIndex:i];
            if (code >= 0xd800 && code <= 0xdbff && i + 1 < [text length])
            {
                const char32_t low = [text characterAtIndex:i + 1];
                if (low >= 0xdc00 && low <= 0xdfff)
                {
                    code = 0x10000 + ((code - 0xd800) << 10) + low - 0xdc00;
                    ++i;
                }
            }
            if (code >= 0x20 && code != 0x7f && !(code >= 0xd800 && code <= 0xdfff) &&
                !(code >= 0xf700 && code <= 0xf8ff))
            {
                state->Push(libe::TextInputEvent{code});
            }
        }
    }
}

@interface LibeWindowDelegate : NSObject <NSWindowDelegate>
{
@public
    WindowState* State;
}
@end

@implementation LibeWindowDelegate
- (BOOL)windowShouldClose:(id)sender
{
    (void)sender;
    if (!State->Closing)
    {
        State->Push(libe::WindowCloseEvent{});
        State->Closing = true;
    }
    return NO;
}
- (void)windowDidResize:(NSNotification*)notification
{
    (void)notification;
    NSRect rect = [State->View convertRectToBacking:[State->View bounds]];
    State->Push(libe::WindowResizeEvent{
        static_cast<uint32_t>(std::max(0.0, rect.size.width)),
        static_cast<uint32_t>(std::max(0.0, rect.size.height))});
}
- (BOOL)windowShouldZoom:(NSWindow*)window toFrame:(NSRect)frame
{
    (void)frame;
    if (![window isZoomed])
    {
        State->NormalGeometry = GetFrameGeometry(window);
    }
    return YES;
}
- (void)windowWillEnterFullScreen:(NSNotification*)notification
{
    (void)notification;
    State->WasZoomedBeforeFullScreen = [State->Window isZoomed];
    if (!State->WasZoomedBeforeFullScreen)
    {
        State->NormalGeometry = GetFrameGeometry(State->Window);
    }
}
- (void)windowDidChangeBackingProperties:(NSNotification*)notification
{
    [State->View layer].contentsScale = [State->Window backingScaleFactor];
    [self windowDidResize:notification];
}
- (void)windowDidMiniaturize:(NSNotification*)notification
{
    (void)notification;
    State->Push(libe::WindowResizeEvent{0, 0});
}
- (void)windowDidDeminiaturize:(NSNotification*)notification
{
    [self windowDidResize:notification];
}
- (void)windowDidExpose:(NSNotification*)notification
{
    (void)notification;
    State->RedrawRequested = true;
}
- (void)windowDidBecomeKey:(NSNotification*)notification
{
    (void)notification;
    State->Push(libe::FocusEvent{true});
}
- (void)windowDidResignKey:(NSNotification*)notification
{
    (void)notification;
    State->StopMouseLook();
    State->Keyboard.Clear();
    State->Push(libe::FocusEvent{false});
}
@end

@interface LibeWindowView : NSView <NSTextInputClient>
{
@public
    WindowState* State;
    NSMutableAttributedString* MarkedText;
    NSRange MarkedSelection;
    BOOL ReceivedCommand;
}
@end

@implementation LibeWindowView
- (void)resetCursorRects
{
    [super resetCursorRects];
    [self addCursorRect:[self visibleRect] cursor:GetCocoaCursor(State->Cursor)];
}
- (BOOL)acceptsFirstResponder
{
    return YES;
}
- (BOOL)isFlipped
{
    return YES;
}
- (void)dealloc
{
    [MarkedText release];
    [super dealloc];
}
- (void)keyDown:(NSEvent*)event
{
    const libe::Key key = TranslateKey(event);
    const BOOL wasComposing = [self hasMarkedText];
    ReceivedCommand = NO;
    [self interpretKeyEvents:@[event]];
    if (key != libe::Key::Count && (ReceivedCommand || (!wasComposing && ![self hasMarkedText])))
    {
        State->Keyboard.SetDown(key, true);
        State->Push(libe::KeyEvent
        {
            .KeyCode = key,
            .IsDown = true,
            .IsRepeat = static_cast<bool>([event isARepeat]),
            .HasShortcutModifier = ([event modifierFlags] & NSEventModifierFlagCommand) != 0,
        });
    }
}
- (void)keyUp:(NSEvent*)event
{
    const libe::Key key = TranslateKey(event);
    if (key != libe::Key::Count)
    {
        State->Keyboard.SetDown(key, false);
        State->Push(libe::KeyEvent{key, false, false});
    }
}
- (void)flagsChanged:(NSEvent*)event
{
    const libe::Key key = TranslateKey(event);
    NSEventModifierFlags flag = 0;
    switch (key)
    {
    case libe::Key::LeftShift: case libe::Key::RightShift: flag = NSEventModifierFlagShift; break;
    case libe::Key::LeftControl: case libe::Key::RightControl: flag = NSEventModifierFlagControl; break;
    case libe::Key::LeftAlt: case libe::Key::RightAlt: flag = NSEventModifierFlagOption; break;
    default: return;
    }
    const bool down = ([event modifierFlags] & flag) != 0 && !State->Keyboard.IsDown(key);
    State->Keyboard.SetDown(key, down);
    State->Push(libe::KeyEvent{key, down, false});
}
- (void)insertText:(id)text replacementRange:(NSRange)range
{
    (void)range;
    NSString* string = [text isKindOfClass:[NSAttributedString class]] ? [text string] : text;
    AppendText(State, string);
    [self unmarkText];
}
- (void)setMarkedText:(id)text selectedRange:(NSRange)selection replacementRange:(NSRange)replacement
{
    MarkedSelection = selection;
    (void)replacement;
    NSAttributedString* value = [text isKindOfClass:[NSAttributedString class]] ? text :
        [[[NSAttributedString alloc] initWithString:text] autorelease];
    if (MarkedText == nil)
    {
        MarkedText = [[NSMutableAttributedString alloc] init];
    }
    [MarkedText setAttributedString:value];
    try
    {
        NSString* string = [value string];
        std::u16string preview;
        preview.reserve([string length]);
        for (NSUInteger index = 0; index < [string length]; ++index)
        {
            preview.push_back([string characterAtIndex:index]);
        }
        State->Push(libe::TextCompositionEvent{std::move(preview)});
    }
    catch (...)
    {
        State->Error = std::current_exception();
    }
}
- (void)unmarkText
{
    if ([self hasMarkedText])
    {
        [MarkedText deleteCharactersInRange:NSMakeRange(0, [MarkedText length])];
        State->Push(libe::TextCompositionEvent{});
    }
}
- (BOOL)hasMarkedText
{
    return [MarkedText length] != 0;
}
- (NSRange)markedRange
{
    return [self hasMarkedText] ? NSMakeRange(0, [MarkedText length]) : NSMakeRange(NSNotFound, 0);
}
- (NSRange)selectedRange
{
    return [self hasMarkedText] ? MarkedSelection : NSMakeRange(NSNotFound, 0);
}
- (NSArray<NSAttributedStringKey>*)validAttributesForMarkedText
{
    return @[];
}
- (NSAttributedString*)attributedSubstringForProposedRange:(NSRange)range actualRange:(NSRangePointer)actual
{
    (void)range;
    if (actual != nullptr)
    {
        *actual = NSMakeRange(NSNotFound, 0);
    }
    return nil;
}
- (NSUInteger)characterIndexForPoint:(NSPoint)point
{
    (void)point;
    return NSNotFound;
}
- (NSRect)firstRectForCharacterRange:(NSRange)range actualRange:(NSRangePointer)actual
{
    (void)range;
    if (actual != nullptr)
    {
        *actual = NSMakeRange(NSNotFound, 0);
    }
    const auto area = State->InputArea.value_or(libe::TextInputArea{0, 0});
    const auto rect = [self convertRectFromBacking:NSMakeRect(area.X, area.Y, 1, 1)];
    return [[self window] convertRectToScreen:[self convertRect:rect toView:nil]];
}
- (void)doCommandBySelector:(SEL)selector
{
    (void)selector;
    ReceivedCommand = YES;
}
- (void)mouseMoved:(NSEvent*)event
{
    if (State->MouseLook)
    {
        const auto scale = self.window.backingScaleFactor;
        State->Push(libe::MouseDeltaEvent
        {
            static_cast<float>([event deltaX] * scale), static_cast<float>([event deltaY] * scale),
        });
        return;
    }
    const NSPoint point = [self convertPoint:[event locationInWindow] fromView:nil];
    const auto scale = self.window.backingScaleFactor;
    State->Push(libe::MouseMoveEvent{static_cast<int32_t>(point.x * scale), static_cast<int32_t>(point.y * scale)});
}
- (void)mouseDragged:(NSEvent*)event
{
    [self mouseMoved:event];
}
- (void)rightMouseDragged:(NSEvent*)event
{
    [self mouseMoved:event];
}
- (void)otherMouseDragged:(NSEvent*)event
{
    [self mouseMoved:event];
}
- (void)sendButton:(NSEvent*)event down:(bool)down
{
    libe::MouseButton button = libe::MouseButton::Count;
    switch ([event type])
    {
    case NSEventTypeLeftMouseDown:
    case NSEventTypeLeftMouseUp:
        button = libe::MouseButton::Left;
        break;
    case NSEventTypeRightMouseDown:
    case NSEventTypeRightMouseUp:
        button = libe::MouseButton::Right;
        break;
    default:
        switch ([event buttonNumber])
        {
        case 2: button = libe::MouseButton::Middle; break;
        case 3: button = libe::MouseButton::X1; break;
        case 4: button = libe::MouseButton::X2; break;
        }
        break;
    }
    if (button != libe::MouseButton::Count)
    {
        const NSPoint point = [self convertPoint:[event locationInWindow] fromView:nil];
        const auto scale = self.window.backingScaleFactor;
        State->Push(libe::MouseButtonEvent
        {
            button, down, static_cast<int32_t>(point.x * scale), static_cast<int32_t>(point.y * scale),
        });
    }
}
- (void)mouseDown:(NSEvent*)event
{
    [self sendButton:event down:true];
}
- (void)mouseUp:(NSEvent*)event
{
    [self sendButton:event down:false];
}
- (void)rightMouseDown:(NSEvent*)event
{
    [self sendButton:event down:true];
}
- (void)rightMouseUp:(NSEvent*)event
{
    [self sendButton:event down:false];
}
- (void)otherMouseDown:(NSEvent*)event
{
    [self sendButton:event down:true];
}
- (void)otherMouseUp:(NSEvent*)event
{
    [self sendButton:event down:false];
}
- (void)scrollWheel:(NSEvent*)event
{
    const bool precise = [event hasPreciseScrollingDeltas];
    // Report small fractional steps for trackpad motion while the camera owns the pointer.
    const float scale = State->MouseLook && precise ? 0.1f : 1.0f;
    const NSPoint point = [self convertPoint:[event locationInWindow] fromView:nil];
    const auto backingScale = self.window.backingScaleFactor;
    State->Push(libe::MouseWheelEvent
    {
        .Horizontal = -static_cast<float>([event scrollingDeltaX]) * scale,
        .Vertical = static_cast<float>([event scrollingDeltaY]) * scale,
        .Position = libe::MouseMoveEvent
        {
            static_cast<int32_t>(point.x * backingScale), static_cast<int32_t>(point.y * backingScale),
        },
        .IsPrecise = precise && !State->MouseLook,
    });
}
@end

@interface LibeMenuTarget : NSObject
{
@public
    WindowState* State;
}
- (void)chooseItem:(NSMenuItem*)item;
- (void)closeEditor:(id)sender;
@end

@implementation LibeMenuTarget
- (void)chooseItem:(NSMenuItem*)item
{
    State->Push(libe::MenuCommandEvent
    {
        .Command = static_cast<uint16_t>([item tag]),
    });
}

- (void)closeEditor:(id)sender
{
    [State->Window performClose:sender];
}
@end

namespace libe
{
    struct PlatformApplication::State : WindowState
    {
        NSPanel* DragPreview = nil;
        NSMenu* MenuBar = nil;
        LibeMenuTarget* MenuTarget = nil;

        ~State() noexcept
        {
            StopMouseLook();
            if (MenuBar && [NSApp mainMenu] == MenuBar)
            {
                [NSApp setMainMenu:nil];
            }
            [MenuBar release];
            [MenuTarget release];
            [DragPreview orderOut:nil];
            [DragPreview close];
            [DragPreview release];
            [Window setDelegate:nil];
            [Window orderOut:nil];
            [Window close];
            [Window release];
            [View release];
            [Delegate release];
        }
    };

    PlatformApplication::PlatformApplication() noexcept = default;
    PlatformApplication::~PlatformApplication() noexcept = default;

    void PlatformApplication::OpenWindow(const WindowDesc& desc)
    {
        if (m_state)
        {
            throw std::logic_error("A window already exists.");
        }
        if (![NSThread isMainThread])
        {
            throw std::logic_error("Cocoa requires the main thread.");
        }
        if (desc.Width == 0 || desc.Height == 0 || desc.Width > 16384 || desc.Height > 16384 ||
            desc.Title.empty() || desc.Title.find('\0') != std::string::npos)
        {
            throw std::invalid_argument("Invalid window description.");
        }

        @autoreleasepool
        {
            NSString* title = [[[NSString alloc] initWithBytes:desc.Title.data() length:desc.Title.size()
                encoding:NSUTF8StringEncoding] autorelease];
            if (title == nil)
            {
                throw std::invalid_argument("Window title must be UTF-8.");
            }
            [NSApplication sharedApplication];
            [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
            auto state = std::make_unique<State>();
            state->Window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, desc.Width, desc.Height)
                styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable |
                    NSWindowStyleMaskResizable backing:NSBackingStoreBuffered defer:NO];
            if (state->Window == nil)
            {
                throw std::runtime_error("Failed to create Cocoa window.");
            }
            [state->Window setReleasedWhenClosed:NO];
            LibeWindowView* view = [[LibeWindowView alloc] initWithFrame:NSMakeRect(0, 0, desc.Width, desc.Height)];
            if (view == nil)
            {
                throw std::runtime_error("Failed to create Cocoa content view.");
            }
            view->State = state.get();
            state->View = view;
            LibeWindowDelegate* delegate = [[LibeWindowDelegate alloc] init];
            if (delegate == nil)
            {
                throw std::runtime_error("Failed to create Cocoa window delegate.");
            }
            delegate->State = state.get();
            state->Delegate = delegate;
            [state->Window setDelegate:delegate];
            [state->Window setContentView:view];
            [state->Window setTitle:title];
            [state->Window setAcceptsMouseMovedEvents:YES];
            if (desc.Placement)
            {
                const auto& normal = desc.Placement->Normal;
                const auto display = desc.Placement->Display.value_or(normal.Position);
                NSScreen* nearest = nil;
                double distance = 0;
                for (NSScreen* screen in [NSScreen screens])
                {
                    const auto area = [screen frame];
                    const auto dx = display.X - std::clamp(display.X, NSMinX(area), NSMaxX(area));
                    const auto dy = display.Y - std::clamp(display.Y, NSMinY(area), NSMaxY(area));
                    const auto squaredDistance = dx * dx + dy * dy;
                    if (nearest == nil || squaredDistance < distance)
                    {
                        nearest = screen;
                        distance = squaredDistance;
                    }
                }
                auto frame = NSMakeRect(normal.Position.X, normal.Position.Y - normal.Height, normal.Width, normal.Height);
                if (nearest != nil)
                {
                    const auto work = [nearest visibleFrame];
                    frame.size.width = std::min(frame.size.width, NSWidth(work));
                    frame.size.height = std::min(frame.size.height, NSHeight(work));
                    frame.origin.x = std::clamp(frame.origin.x, NSMinX(work), NSMaxX(work) - NSWidth(frame));
                    frame.origin.y = std::clamp(frame.origin.y, NSMinY(work), NSMaxY(work) - NSHeight(frame));
                }
                [state->Window setFrame:frame display:NO];
            }
            else if (desc.Position)
            {
                [state->Window setFrameTopLeftPoint:NSMakePoint(desc.Position->X, desc.Position->Y)];
            }
            else
            {
                [state->Window center];
            }
            state->NormalGeometry = GetFrameGeometry(state->Window);
            [state->Window makeKeyAndOrderFront:nil];
            if (desc.Placement && desc.Placement->IsMaximized && ![state->Window isZoomed])
            {
                [state->Window zoom:nil];
            }
            [state->Window makeFirstResponder:view];
            [NSApp activateIgnoringOtherApps:YES];
            state->RethrowError();
            m_state = std::move(state);
        }
    }

    WindowGeometry PlatformApplication::GetWindowGeometry() const noexcept
    {
        const auto frame = [m_state->Window frame];
        const auto content = [m_state->View bounds];
        return WindowGeometry
        {
            .Position = WindowPoint{NSMinX(frame), NSMaxY(frame)},
            .Width = static_cast<uint32_t>(std::round(content.size.width)),
            .Height = static_cast<uint32_t>(std::round(content.size.height)),
        };
    }

    std::optional<WindowPlacement> PlatformApplication::GetWindowPlacement() const noexcept
    {
        if (!m_state || m_state->Window == nil)
        {
            return std::nullopt;
        }
        NSWindow* window = m_state->Window;
        const bool fullScreen = ([window styleMask] & NSWindowStyleMaskFullScreen) != 0;
        const bool maximized = fullScreen ? m_state->WasZoomedBeforeFullScreen : [window isZoomed];
        NSScreen* screen = [window screen];
        const auto displayFrame = [screen frame];
        return WindowPlacement
        {
            .Normal = maximized || fullScreen ? m_state->NormalGeometry : GetFrameGeometry(window),
            .IsMaximized = maximized,
            .Display = screen != nil ? std::optional(WindowPoint{NSMidX(displayFrame), NSMidY(displayFrame)}) : std::nullopt,
        };
    }

    WindowPoint PlatformApplication::ToScreen(WindowPoint client) const noexcept
    {
        const auto scale = m_state->Window.backingScaleFactor;
        const auto point = NSMakePoint(client.X / scale, client.Y / scale);
        const auto windowPoint = [m_state->View convertPoint:point toView:nil];
        const auto screen = [m_state->Window convertPointToScreen:windowPoint];
        return WindowPoint{screen.x, screen.y};
    }

    WindowPoint PlatformApplication::FromScreen(WindowPoint screen) const noexcept
    {
        const auto windowPoint = [m_state->Window convertPointFromScreen:NSMakePoint(screen.X, screen.Y)];
        const auto point = [m_state->View convertPoint:windowPoint fromView:nil];
        const auto scale = m_state->Window.backingScaleFactor;
        return WindowPoint{point.x * scale, point.y * scale};
    }

    void PlatformApplication::ShowDragPreview(WindowPoint screen) const noexcept
    {
        constexpr CGFloat kWidth = 108;
        constexpr CGFloat kHeight = 26;
        constexpr CGFloat kOffset = 14;
        @autoreleasepool
        {
            auto& preview = m_state->DragPreview;
            if (preview == nil)
            {
                preview = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, kWidth, kHeight)
                    styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel
                    backing:NSBackingStoreBuffered defer:NO];
                [preview setReleasedWhenClosed:NO];
                [preview setTitle:@"Move tab"];
                [preview setLevel:NSFloatingWindowLevel];
                [preview setIgnoresMouseEvents:YES];
                [preview setBackgroundColor:[NSColor windowBackgroundColor]];
                [preview setAlphaValue:0.9];
                NSTextField* label = [NSTextField labelWithString:@"Move tab"];
                [label setFrame:NSMakeRect(0, 4, kWidth, kHeight - 8)];
                [label setAlignment:NSTextAlignmentCenter];
                [[preview contentView] addSubview:label];
            }

            auto x = screen.X + kOffset;
            auto y = screen.Y - kOffset - kHeight;
            for (NSScreen* display in [NSScreen screens])
            {
                if (NSPointInRect(NSMakePoint(screen.X, screen.Y), display.frame))
                {
                    if (x + kWidth > NSMaxX(display.visibleFrame))
                    {
                        x = screen.X - kOffset - kWidth;
                    }
                    if (y < NSMinY(display.visibleFrame))
                    {
                        y = screen.Y + kOffset;
                    }
                    break;
                }
            }
            [preview setFrameOrigin:NSMakePoint(x, y)];
            [preview orderFront:nil];
        }
    }

    void PlatformApplication::HideDragPreview() const noexcept
    {
        [m_state->DragPreview orderOut:nil];
    }

    void PlatformApplication::CloseWindow() noexcept
    {
        m_state.reset();
    }

    void PlatformApplication::ActivateWindow() const noexcept
    {
        if ([m_state->Window isMiniaturized])
        {
            [m_state->Window deminiaturize:nil];
        }
        [m_state->Window makeKeyAndOrderFront:nil];
        [NSApp activateIgnoringOtherApps:YES];
    }

    void PlatformApplication::SetMenuBar(std::span<const MenuBarItem> items) const
    {
        @autoreleasepool
        {
            auto* menu = [[[NSMenu alloc] initWithTitle:@""] autorelease];
            auto* target = [[[LibeMenuTarget alloc] init] autorelease];
            target->State = m_state.get();

            auto* application = [menu addItemWithTitle:@"libeEngine" action:nullptr keyEquivalent:@""];
            auto* applicationMenu = [[[NSMenu alloc] initWithTitle:@"libeEngine"] autorelease];
            [application setSubmenu:applicationMenu];
            auto* quit = [applicationMenu addItemWithTitle:@"Quit libeEngine" action:@selector(closeEditor:)
                keyEquivalent:@"q"];
            [quit setTarget:target];

            std::string_view current;
            NSMenu* submenu = nil;
            for (const auto& item : items)
            {
                if (item.Menu != current)
                {
                    current = item.Menu;
                    auto* title = [[[NSString alloc] initWithBytes:current.data() length:current.size()
                        encoding:NSUTF8StringEncoding] autorelease];
                    auto* group = [menu addItemWithTitle:title action:nullptr keyEquivalent:@""];
                    submenu = [[[NSMenu alloc] initWithTitle:title] autorelease];
                    [submenu setAutoenablesItems:NO];
                    [group setSubmenu:submenu];
                }

                auto* label = [[[NSString alloc] initWithBytes:item.Label.data() length:item.Label.size()
                    encoding:NSUTF8StringEncoding] autorelease];
                auto* entry = [submenu addItemWithTitle:label action:@selector(chooseItem:) keyEquivalent:@""];
                [entry setTag:item.Command];
                [entry setTarget:target];
                [entry setEnabled:item.IsEnabled];
            }

            [NSApp setMainMenu:menu];
            [m_state->MenuBar release];
            [m_state->MenuTarget release];
            m_state->MenuBar = [menu retain];
            m_state->MenuTarget = [target retain];
        }
    }

    void PlatformApplication::SetMenuItemEnabled(uint16_t command, bool enabled) const noexcept
    {
        for (NSMenuItem* group in [m_state->MenuBar itemArray])
        {
            if (auto* item = [[group submenu] itemWithTag:command])
            {
                [item setEnabled:enabled];
                return;
            }
        }
    }

    uint32_t PlatformApplication::GetMenuBarHeight() const noexcept
    {
        return 0;
    }

    void PlatformApplication::SetTextInputArea(std::optional<TextInputArea> area) noexcept
    {
        if (!m_state || m_state->InputArea == area)
        {
            return;
        }

        m_state->InputArea = area;
        auto* view = (LibeWindowView*)m_state->View;
        if (!area)
        {
            [[view inputContext] discardMarkedText];
            [view unmarkText];
        }
        [[view inputContext] invalidateCharacterCoordinates];
    }

    void PlatformApplication::SetMouseCursor(MouseCursor cursor) noexcept
    {
        if (!m_state || m_state->Cursor == cursor)
        {
            return;
        }

        @autoreleasepool
        {
            m_state->Cursor = cursor;
            NSWindow* window = m_state->Window;
            NSView* view = m_state->View;
            [window invalidateCursorRectsForView:view];
            const NSPoint point = [view convertPoint:[window mouseLocationOutsideOfEventStream] fromView:nil];
            if ([window isKeyWindow] && NSMouseInRect(point, [view visibleRect], [view isFlipped]))
            {
                [GetCocoaCursor(cursor) set];
            }
        }
    }

    void PlatformApplication::SetMouseLook(bool enabled, std::optional<MouseMoveEvent> capturePoint) noexcept
    {
        if (!m_state || m_state->MouseLook == enabled)
        {
            return;
        }
        if (!enabled)
        {
            m_state->StopMouseLook();
            return;
        }
        if ([m_state->Window isKeyWindow] && (capturePoint || ([NSEvent pressedMouseButtons] & 2) != 0) &&
            CGAssociateMouseAndMouseCursorPosition(false) == kCGErrorSuccess)
        {
            [NSCursor hide];
            m_state->MouseLook = true;
        }
    }

    WindowSurface PlatformApplication::GetWindowSurface() const
    {
        if (!m_state)
        {
            throw std::logic_error("No window exists.");
        }
        const NSRect bounds = [m_state->View convertRectToBacking:[m_state->View bounds]];
        const bool visible = [m_state->Window isVisible] && ![m_state->Window isMiniaturized] &&
            ![m_state->View isHiddenOrHasHiddenAncestor];
        return WindowSurface{.System = WindowSystem::Cocoa, .DisplayHandle = nullptr,
            .WindowHandle = reinterpret_cast<uintptr_t>(m_state->View),
            .Width = visible ? static_cast<uint32_t>(std::max(0.0, bounds.size.width)) : 0,
            .Height = visible ? static_cast<uint32_t>(std::max(0.0, bounds.size.height)) : 0,
            .DpiScale = static_cast<float>([m_state->Window backingScaleFactor]),
        };
    }

    std::vector<PlatformEvent> PlatformApplication::TakeEvents()
    {
        if (!m_state)
        {
            throw std::logic_error("No window exists.");
        }
        m_state->RethrowError();
        std::vector<PlatformEvent> events;
        events.swap(m_state->Events);
        return events;
    }

    bool PlatformApplication::PollEvents()
    {
        if (!m_state || m_state->Closing)
        {
            if (m_state)
            {
                m_state->RethrowError();
            }
            return false;
        }
        m_state->RethrowError();
        @autoreleasepool
        {
            for (;;)
            {
                NSEvent* event = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:[NSDate distantPast]
                    inMode:NSDefaultRunLoopMode dequeue:YES];
                if (event == nil)
                {
                    break;
                }
                [NSApp sendEvent:event];
                m_state->RethrowError();
            }
        }
        return !m_state->Closing;
    }

    bool PlatformApplication::ConsumeRedrawRequest() noexcept
    {
        return m_state && std::exchange(m_state->RedrawRequested, false);
    }

    bool PlatformApplication::WaitForEvents(int timeoutMs)
    {
        if (!m_state || m_state->Closing)
        {
            if (m_state)
            {
                m_state->RethrowError();
            }
            return false;
        }
        m_state->RethrowError();
        if (!m_state->Events.empty())
        {
            return PollEvents();
        }
        @autoreleasepool
        {
            m_state->WaitingForEvent = true;
            NSDate* deadline = timeoutMs < 0 ? [NSDate distantFuture] : [NSDate dateWithTimeIntervalSinceNow:timeoutMs / 1000.0];
            NSEvent* event = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:deadline
                inMode:NSDefaultRunLoopMode dequeue:YES];
            m_state->WaitingForEvent = false;
            if (event != nil)
            {
                [NSApp sendEvent:event];
                m_state->RethrowError();
            }
        }
        return PollEvents();
    }
}
