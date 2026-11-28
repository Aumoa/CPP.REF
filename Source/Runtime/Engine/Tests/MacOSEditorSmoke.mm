#include "Launch.h"

#import <Cocoa/Cocoa.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <exception>
#include <stdexcept>
#include <vector>

namespace
{
    void Require(bool condition, const char* message)
    {
        if (!condition)
        {
            throw std::runtime_error(message);
        }
    }

    NSBitmapImageRep* Capture(NSWindow* window, NSString* directory, NSString* name)
    {
        NSString* path = [directory stringByAppendingPathComponent:name];
        NSTask* task = [[[NSTask alloc] init] autorelease];
        task.executableURL = [NSURL fileURLWithPath:@"/usr/sbin/screencapture"];
        task.arguments = @[@"-x", @"-o", @"-l", [[NSNumber numberWithInteger:window.windowNumber] stringValue], path];
        Require([task launchAndReturnError:nil], "Cannot launch editor screenshot probe.");
        [task waitUntilExit];
        Require(task.terminationStatus == 0, "Editor pixel validation requires screen recording access.");
        NSBitmapImageRep* captured = [NSBitmapImageRep imageRepWithData:[NSData dataWithContentsOfFile:path]];
        Require(captured != nil, "Cannot decode editor screenshot.");
        NSBitmapImageRep* image = [captured bitmapImageRepByConvertingToColorSpace:[NSColorSpace sRGBColorSpace]
            renderingIntent:NSColorRenderingIntentRelativeColorimetric];
        Require(image != nil, "Cannot convert editor screenshot color profile.");
        return image;
    }

    void SendMouse(NSWindow* window, NSEventType type, double x, double y)
    {
        NSView* view = window.contentView;
        const NSPoint point = [view convertPoint:[view convertPointFromBacking:NSMakePoint(x, y)] toView:nil];
        NSEvent* event = [NSEvent mouseEventWithType:type location:point modifierFlags:0
            timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:window.windowNumber context:nil
            eventNumber:1 clickCount:1 pressure:1.0];

        // Drive the content view's real responders without changing the desktop pointer.
        switch (type)
        {
        case NSEventTypeLeftMouseDown:
            [view mouseDown:event];
            break;
        case NSEventTypeLeftMouseDragged:
            [view mouseDragged:event];
            break;
        case NSEventTypeLeftMouseUp:
            [view mouseUp:event];
            break;
        case NSEventTypeRightMouseDown:
            [view rightMouseDown:event];
            break;
        case NSEventTypeRightMouseDragged:
            [view rightMouseDragged:event];
            break;
        case NSEventTypeRightMouseUp:
            [view rightMouseUp:event];
            break;
        default:
            break;
        }
    }

    void Click(NSWindow* window, double x, double y)
    {
        SendMouse(window, NSEventTypeLeftMouseDown, x, y);
        SendMouse(window, NSEventTypeLeftMouseUp, x, y);
    }

    void RightClick(NSWindow* window, double x, double y)
    {
        SendMouse(window, NSEventTypeRightMouseDown, x, y);
        SendMouse(window, NSEventTypeRightMouseUp, x, y);
    }

    void DragSplitter(NSWindow* window, double x, double y, double delta)
    {
        SendMouse(window, NSEventTypeLeftMouseDown, x, y);
        SendMouse(window, NSEventTypeLeftMouseDragged, x + delta, y);
        SendMouse(window, NSEventTypeLeftMouseUp, x + delta, y);
    }

    void SetStrafeRight(NSWindow* window, double x, double y, bool down)
    {
        NSEvent* event = [NSEvent keyEventWithType:(down ? NSEventTypeKeyDown : NSEventTypeKeyUp)
            location:NSZeroPoint modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime
            windowNumber:window.windowNumber context:nil characters:@"d" charactersIgnoringModifiers:@"d"
            isARepeat:NO keyCode:2];
        if (down)
        {
            [window.contentView keyDown:event];
            SendMouse(window, NSEventTypeRightMouseDown, x, y);
        }
        else
        {
            [window.contentView keyUp:event];
            SendMouse(window, NSEventTypeRightMouseUp, x, y);
        }
    }

    NSWindow* FindWindow(NSString* title, bool visibleOnly = false)
    {
        for (NSWindow* window in NSApp.windows)
        {
            if ([window.title isEqualToString:title] && (!visibleOnly || window.isVisible))
            {
                return window;
            }
        }
        return nil;
    }

    NSPoint ConvertClientPoint(NSWindow* source, NSWindow* destination, double x, double y)
    {
        NSView* view = source.contentView;
        const auto origin = [view convertPoint:[view convertPointFromBacking:NSMakePoint(x, y)] toView:nil];
        const auto screen = [source convertPointToScreen:origin];
        NSView* target = destination.contentView;
        const auto point = [target convertPoint:[destination convertPointFromScreen:screen] fromView:nil];
        return [target convertPointToBacking:point];
    }

    bool Validate(NSWindow* window, NSString* directory, NSString* name, std::array<uint32_t, 2>& handles, bool expectsSplitters = true)
    {
        NSBitmapImageRep* image = Capture(window, directory, name);
        NSView* view = window.contentView;
        const NSSize extent = [view convertSizeToBacking:view.bounds.size];
        const double width = extent.width;
        const double height = extent.height;
        const double title = window.frame.size.height - view.bounds.size.height;
        // Export unscaled sRGB client pixels for the same C# workspace validator used on Windows/Linux.
        Require(!image.isPlanar && image.bitsPerSample == 8 &&
            (image.samplesPerPixel == 3 || image.samplesPerPixel == 4), "Unsupported screenshot bitmap layout.");
        const uint32_t size[]
        {
            static_cast<uint32_t>(width), static_cast<uint32_t>(height),
        };
        const NSInteger top = std::lround(title * image.pixelsHigh / window.frame.size.height);
        // The compositor can still be presenting the previous extent after a resize or restore.
        if (image.pixelsWide != size[0] || image.pixelsHigh - top != size[1])
        {
            return false;
        }

        const NSInteger offset = (image.bitmapFormat & NSBitmapFormatAlphaFirst) != 0 ? 1 : 0;
        std::vector<uint8_t> rgb(static_cast<size_t>(size[0]) * size[1] * 3);
        for (uint32_t y = 0; y < size[1]; ++y)
        {
            const auto* row = image.bitmapData + (top + y) * image.bytesPerRow;
            for (uint32_t x = 0; x < size[0]; ++x)
            {
                for (uint32_t channel = 0; channel < 3; ++channel)
                {
                    rgb[(static_cast<size_t>(y) * size[0] + x) * 3 + channel] =
                        row[x * image.samplesPerPixel + offset + channel];
                }
            }
        }
        std::size_t count = 0;
        for (uint32_t x = 0; x + 3 < size[0] && count < handles.size(); ++x)
        {
            const auto pixel = (static_cast<size_t>(size[1] - 8) * size[0] + x) * 3;
            const auto handle = std::span(rgb).subspan(pixel, 4 * 3);
            if (std::ranges::all_of(handle, [](uint8_t channel)
            {
                return channel >= 108 && channel <= 128;
            }))
            {
                handles[count++] = x;
                x += 3;
            }
        }
        if (expectsSplitters && count < handles.size())
        {
            return false;
        }

        NSMutableData* data = [NSMutableData dataWithBytes:size length:sizeof(size)];
        [data appendBytes:rgb.data() length:rgb.size()];
        NSString* rawName = [[name stringByDeletingPathExtension] stringByAppendingPathExtension:@"rgb"];
        Require([data writeToFile:[directory stringByAppendingPathComponent:rawName] atomically:YES],
            "Cannot write client pixel probe data.");
        std::printf("EDITOR_PIXELS_PASS: %.0fx%.0f %s\n", width, height, [[directory stringByAppendingPathComponent:name] UTF8String]);
        return true;
    }
}

int main(int argc, char** argv)
{
    @autoreleasepool
    {
        if (argc != 4 && argc != 5)
        {
            std::fputs("Expected an editor capture directory and --project <manifest>.\n", stderr);
            return 1;
        }
        const bool restoring = argc == 5;
        NSString* directory = [NSString stringWithUTF8String:argv[1]];
        if (directory == nil || ![[NSFileManager defaultManager] createDirectoryAtPath:directory
            withIntermediateDirectories:YES attributes:nil error:nil])
        {
            return 1;
        }

        // Drive the unmodified production LaunchApplication, Engine and editor configuration.
        // This native test entry replaces only main in its isolated BuildTool fixture.
        __block int stage = 0;
        __block std::array<uint32_t, 2> handles;
        __block std::exception_ptr failure;
        [NSApplication sharedApplication];
        const auto validationStart = std::chrono::steady_clock::now();
        NSTimer* timer = [NSTimer scheduledTimerWithTimeInterval:0.7 repeats:YES block:^(NSTimer* timer)
        {
            NSWindow* window = FindWindow(@"Chess - Editor");
            try
            {
                Require(std::chrono::steady_clock::now() - validationStart < std::chrono::seconds(28),
                    "Timed out waiting for editor window readiness.");
                Require(window != nil, "Production editor did not open its window.");
                if (restoring)
                {
                    NSWindow* floating = FindWindow(@"libeEngine - Floating", true);
                    if (floating == nil || floating.contentView.bounds.size.width != 420 ||
                        floating.contentView.bounds.size.height != 300)
                    {
                        return;
                    }

                    if (!Validate(window, directory, @"layout-reopened-main.png", handles, false) ||
                        !Validate(floating, directory, @"layout-reopened-floating.png", handles, false))
                    {
                        return;
                    }
                    stage = 30;
                    [timer invalidate];
                    [window performClose:nil];
                    return;
                }

                switch (stage)
                {
                case 0:
                    Require([window.title isEqualToString:@"Chess - Editor"], "Unexpected editor window title.");
                    if (!Validate(window, directory, @"initial.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    [window setContentSize:NSMakeSize(480, 300)];
                    break;
                case 1:
                    if (!Validate(window, directory, @"resized-small.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    [window setContentSize:NSMakeSize(800, 500)];
                    break;
                case 2:
                    if (!Validate(window, directory, @"resized-large.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    [window miniaturize:nil];
                    break;
                case 3:
                    Require(window.isMiniaturized, "Editor did not suspend.");
                    [window deminiaturize:nil];
                    ++stage;
                    break;
                case 4:
                    Require(!window.isMiniaturized, "Editor did not restore.");
                    if (!Validate(window, directory, @"restored.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    DragSplitter(window, handles[0] + 2,
                        [window.contentView convertSizeToBacking:window.contentView.bounds.size].height / 2, 48);
                    break;
                case 5:
                    if (!Validate(window, directory, @"left-splitter-dragged.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    DragSplitter(window, handles[1] + 2,
                        [window.contentView convertSizeToBacking:window.contentView.bounds.size].height / 2, -32);
                    break;
                case 6:
                    if (!Validate(window, directory, @"right-splitter-dragged.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    Click(window, handles[0] + 4 + 115, 14);
                    break;
                case 7:
                    if (!Validate(window, directory, @"scene-view.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    {
                        const auto height = [window.contentView convertSizeToBacking:window.contentView.bounds.size].height - 30;
                        Click(window, (handles[0] + handles[1] + 4) / 2 + 0.13 * height, 30 + 0.67 * height);
                    }
                    break;
                case 8:
                    if (!Validate(window, directory, @"scene-view-picked.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    {
                        const auto height = [window.contentView convertSizeToBacking:window.contentView.bounds.size].height - 30;
                        DragSplitter(window, (handles[0] + handles[1] + 4) / 2 + 0.135 * height + 38,
                            30 + 0.67 * height, 28);
                    }
                    break;
                case 9:
                    if (!Validate(window, directory, @"gizmo-committed.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    Click(window, (handles[0] + handles[1]) / 2, 65);
                    break;
                case 10:
                    if (!Validate(window, directory, @"scene-view-cleared.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    {
                        const auto extent = [window.contentView convertSizeToBacking:window.contentView.bounds.size];
                        const auto x = (handles[0] + handles[1]) / 2;
                        const auto y = extent.height / 2;
                        SetStrafeRight(window, x, y, true);
                        [NSTimer scheduledTimerWithTimeInterval:0.2 repeats:NO block:^(NSTimer*)
                        {
                            SetStrafeRight(window, x, y, false);
                        }];
                    }
                    break;
                case 11:
                    if (!Validate(window, directory, @"scene-view-strafed.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    {
                        const auto extent = [window.contentView convertSizeToBacking:window.contentView.bounds.size];
                        const auto x = (handles[0] + handles[1]) / 2;
                        const auto y = extent.height / 2;
                        SendMouse(window, NSEventTypeRightMouseDown, x, y);
                        SendMouse(window, NSEventTypeRightMouseDragged, x, y - 100);
                        SendMouse(window, NSEventTypeRightMouseUp, x, y - 100);
                    }
                    break;
                case 12:
                    if (!Validate(window, directory, @"scene-view-look.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    Click(window, handles[0] + 12, 14);
                    Click(window, 36, 46);
                    break;
                case 13:
                    if (!Validate(window, directory, @"actor-inspector.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    Click(window, handles[1] + 4 + 20, 53);
                    break;
                case 14:
                    if (!Validate(window, directory, @"actor-inactive.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    Click(window, handles[1] + 4 + 20, 53);
                    RightClick(window, 24, 70);
                    break;
                case 15:
                    if (!Validate(window, directory, @"outliner-menu.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    Click(window, 44, 172);
                    break;
                case 16:
                    if (!Validate(window, directory, @"box-deleted.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    RightClick(window, 24, 120);
                    Click(window, 44, 134);
                    break;
                case 17:
                    if (!Validate(window, directory, @"box-added.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    SendMouse(window, NSEventTypeLeftMouseDown, handles[0] + 4 + 20, 14);
                    SendMouse(window, NSEventTypeLeftMouseDragged, handles[0] + 4 + 230, 14);
                    break;
                case 18:
                    if (!Validate(window, directory, @"tab-reorder-preview.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    SendMouse(window, NSEventTypeLeftMouseUp, handles[0] + 4 + 230, 14);
                    break;
                case 19:
                    if (!Validate(window, directory, @"tab-reordered.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    SendMouse(window, NSEventTypeLeftMouseDown, handles[0] + 4 + 120, 14);
                    SendMouse(window, NSEventTypeLeftMouseDragged, 160, 250);
                    break;
                case 20:
                    if (!Validate(window, directory, @"tab-transfer-preview.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    SendMouse(window, NSEventTypeLeftMouseUp, 160, 250);
                    break;
                case 21:
                    if (!Validate(window, directory, @"tab-transferred.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    // Keep Properties' original group occupied during the temporary split.
                    SendMouse(window, NSEventTypeLeftMouseDown, 108, 14);
                    SendMouse(window, NSEventTypeLeftMouseDragged, handles[1] + 150, 14);
                    SendMouse(window, NSEventTypeLeftMouseUp, handles[1] + 150, 14);
                    // Drop Properties at the bottom edge of the centre group.
                    SendMouse(window, NSEventTypeLeftMouseDown, handles[1] + 24, 14);
                    SendMouse(window, NSEventTypeLeftMouseDragged, (handles[0] + handles[1]) / 2, 475);
                    SendMouse(window, NSEventTypeLeftMouseUp, (handles[0] + handles[1]) / 2, 475);
                    break;
                case 22:
                    if (!Validate(window, directory, @"tab-split-bottom.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    SendMouse(window, NSEventTypeLeftMouseDown, handles[0] + 24, 266);
                    SendMouse(window, NSEventTypeLeftMouseDragged, handles[1] + 24, 14);
                    SendMouse(window, NSEventTypeLeftMouseUp, handles[1] + 24, 14);
                    break;
                case 23:
                    if (!Validate(window, directory, @"tab-split-collapsed.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    SendMouse(window, NSEventTypeLeftMouseDown, 150, 14);
                    SendMouse(window, NSEventTypeLeftMouseDragged, -40, 160);
                    break;
                case 24:
                    if (FindWindow(@"Move tab", true) == nil)
                    {
                        break;
                    }

                    ++stage;
                    SendMouse(window, NSEventTypeLeftMouseUp, -40, 160);
                    break;
                case 25:
                {
                    NSWindow* floating = FindWindow(@"libeEngine - Floating", true);
                    auto unused = handles;
                    if (floating == nil || !Validate(floating, directory, @"tab-floating.png", unused, false))
                    {
                        break;
                    }

                    ++stage;
                    const auto point = ConvertClientPoint(window, floating, handles[1] + 24, 14);
                    SendMouse(floating, NSEventTypeLeftMouseDown, 20, 14);
                    SendMouse(floating, NSEventTypeLeftMouseDragged, point.x, point.y);
                    SendMouse(floating, NSEventTypeLeftMouseUp, point.x, point.y);
                    break;
                }
                case 26:
                    if (FindWindow(@"libeEngine - Floating", true) != nil ||
                        !Validate(window, directory, @"tab-redocked.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    SendMouse(window, NSEventTypeLeftMouseDown, 20, 14);
                    SendMouse(window, NSEventTypeLeftMouseDragged, handles[0] + 12, 14);
                    SendMouse(window, NSEventTypeLeftMouseUp, handles[0] + 12, 14);
                    break;
                case 27:
                    if (!Validate(window, directory, @"default-group-collapsed.png", handles, false))
                    {
                        break;
                    }

                    ++stage;
                    SendMouse(window, NSEventTypeLeftMouseDown, handles[0] + 24, 14);
                    SendMouse(window, NSEventTypeLeftMouseDragged, -40, 160);
                    SendMouse(window, NSEventTypeLeftMouseUp, -40, 160);
                    break;
                case 28:
                {
                    NSWindow* floating = FindWindow(@"libeEngine - Floating", true);
                    if (floating == nil)
                    {
                        break;
                    }

                    [floating setContentSize:NSMakeSize(420, 300)];
                    const auto bounds = floating.frame;
                    [floating setFrameTopLeftPoint:NSMakePoint(NSMinX(bounds) + 40, NSMaxY(bounds) - 20)];
                    ++stage;
                    break;
                }
                case 29:
                {
                    NSWindow* floating = FindWindow(@"libeEngine - Floating", true);
                    if (floating == nil || !Validate(floating, directory, @"layout-before-floating.png", handles, false))
                    {
                        break;
                    }

                    ++stage;
                    [timer invalidate];
                    [window performClose:nil];
                    break;
                }
                }
            }
            catch (...)
            {
                failure = std::current_exception();
                [timer invalidate];
                [window performClose:nil];
            }
        }];
        const int result = libe::LaunchApplication(std::span<const char* const>(argv + 2, 2));
        [timer invalidate];
        if (failure)
        {
            try
            {
                std::rethrow_exception(failure);
            }
            catch (const std::exception& error)
            {
                std::fprintf(stderr, "%s\n", error.what());
            }
            return 1;
        }
        if (result != 0 || stage != 30)
        {
            return 1;
        }
        std::puts("MACOS_EDITOR_PASS: production launch, Game and Scene views, mouse look, splitters, resize, suspend/restore, close.");
        return 0;
    }
}
