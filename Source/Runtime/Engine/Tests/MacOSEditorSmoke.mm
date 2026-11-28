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
            eventNumber:1 clickCount:1 pressure:type == NSEventTypeLeftMouseUp ? 0.0 : 1.0];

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
        default:
            break;
        }
    }

    void Click(NSWindow* window, double x, double y)
    {
        SendMouse(window, NSEventTypeLeftMouseDown, x, y);
        SendMouse(window, NSEventTypeLeftMouseUp, x, y);
    }

    std::array<double, 2> GetPropertyFieldPoint(NSWindow* window, uint32_t rightSplitter,
        int row, int column, bool label = false)
    {
        const auto extent = [window.contentView convertSizeToBacking:window.contentView.bounds.size];
        const auto paneLeft = rightSplitter + 8;
        const auto width = extent.width - paneLeft - 16;
        const bool stacked = width < 193;
        const auto labelWidth = stacked ? 0 : std::floor(std::min(width - 129, std::clamp(width * 0.34, 64.0, 144.0))) + 4;
        const auto fieldWidth = (width - labelWidth - 8) / 3;
        const auto componentLabelWidth = label ? 0 : std::floor(std::min(11.0, fieldWidth * 0.4));
        return
        {
            paneLeft + 10 + labelWidth + std::round(column * (fieldWidth + 4)) + componentLabelWidth,
            40.0 + (stacked ? 22 + row * 48 : row * 26),
        };
    }

    void ClickPropertyField(NSWindow* window, uint32_t rightSplitter, int row, int column)
    {
        const auto [x, y] = GetPropertyFieldPoint(window, rightSplitter, row, column);
        Click(window, x, y);
    }

    void DragSplitter(NSWindow* window, double x, double y, double delta)
    {
        SendMouse(window, NSEventTypeLeftMouseDown, x, y);
        SendMouse(window, NSEventTypeLeftMouseDragged, x + delta, y);
        SendMouse(window, NSEventTypeLeftMouseUp, x + delta, y);
    }

    void CancelPositionEdit(NSWindow* window)
    {
        for (const auto type : std::array{NSEventTypeKeyDown, NSEventTypeKeyUp})
        {
            NSEvent* event = [NSEvent keyEventWithType:type location:NSZeroPoint modifierFlags:0
                timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:window.windowNumber context:nil
                characters:@"\x1b" charactersIgnoringModifiers:@"\x1b" isARepeat:NO keyCode:53];
            if (type == NSEventTypeKeyDown)
            {
                [window.contentView keyDown:event];
            }
            else
            {
                [window.contentView keyUp:event];
            }
        }
    }

    bool Validate(NSWindow* window, NSString* directory, NSString* name, std::array<uint32_t, 2>& handles)
    {
        NSBitmapImageRep* image = Capture(window, directory, name);
        NSView* view = window.contentView;
        const NSSize extent = [view convertSizeToBacking:view.bounds.size];
        const double width = extent.width;
        const double height = extent.height;
        const double title = window.frame.size.height - view.bounds.size.height;
        // Export unscaled sRGB client pixels for the same C# scene/FPS validator used on Windows/Linux.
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
        for (uint32_t x = 0; x + 7 < size[0] && count < handles.size(); ++x)
        {
            const auto pixel = (static_cast<size_t>(size[1] - 8) * size[0] + x) * 3;
            if (rgb[pixel] >= 108 && rgb[pixel] <= 128 &&
                rgb[pixel + 1] >= 108 && rgb[pixel + 1] <= 128 &&
                rgb[pixel + 2] >= 108 && rgb[pixel + 2] <= 128)
            {
                handles[count++] = x;
                x += 7;
            }
        }
        if (count < handles.size() || handles[1] < 29)
        {
            return false;
        }

        // A cold Debug initialization can leave the initial FPS placeholder visible at the
        // first timer callback. Poll for numeric ink rather than treating that frame as final.
        uint32_t numericRows = 0;
        for (uint32_t y = 30; y < 86; ++y)
        {
            for (uint32_t x = handles[1] - 29; x < handles[1] - 16; ++x)
            {
                const auto pixel = (static_cast<size_t>(y) * size[0] + x) * 3;
                if (rgb[pixel] > 128 && rgb[pixel + 1] > 128 && rgb[pixel + 2] > 128)
                {
                    ++numericRows;
                    break;
                }
            }
        }
        if (numericRows < 7)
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
        if (argc != 4)
        {
            std::fputs("Expected an editor capture directory and --project <manifest>.\n", stderr);
            return 1;
        }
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
            NSWindow* window = NSApp.windows.firstObject;
            try
            {
                Require(std::chrono::steady_clock::now() - validationStart < std::chrono::seconds(15),
                    "Timed out waiting for editor window/FPS readiness.");
                Require(window != nil, "Production editor did not open its window.");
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
                    DragSplitter(window, handles[0] + 4,
                        [window.contentView convertSizeToBacking:window.contentView.bounds.size].height / 2, 48);
                    break;
                case 5:
                    if (!Validate(window, directory, @"left-splitter-dragged.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    DragSplitter(window, handles[1] + 4,
                        [window.contentView convertSizeToBacking:window.contentView.bounds.size].height / 2, -32);
                    break;
                case 6:
                    if (!Validate(window, directory, @"right-splitter-dragged.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    Click(window, 24, 68);
                    ClickPropertyField(window, handles[1], 1, 0);
                    [(id<NSTextInputClient>)window.contentView insertText:@"-0.1"
                        replacementRange:NSMakeRange(NSNotFound, 0)];
                    break;
                case 7:
                    if (!Validate(window, directory, @"camera-managed-drawer-preview.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    CancelPositionEdit(window);
                    break;
                case 8:
                    if (!Validate(window, directory, @"camera-managed-drawer-canceled.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    Click(window, 24, 46);
                    break;
                case 9:
                    if (!Validate(window, directory, @"actor-selected.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    {
                        const auto [x, y] = GetPropertyFieldPoint(window, handles[1], 0, 0, true);
                        SendMouse(window, NSEventTypeLeftMouseDown, x, y);
                        SendMouse(window, NSEventTypeLeftMouseDragged, x + 30, y);
                    }
                    break;
                case 10:
                    if (!Validate(window, directory, @"actor-position-preview.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    CancelPositionEdit(window);
                    {
                        const auto [x, y] = GetPropertyFieldPoint(window, handles[1], 0, 0, true);
                        SendMouse(window, NSEventTypeLeftMouseUp, x + 30, y);
                    }
                    break;
                case 11:
                    if (!Validate(window, directory, @"actor-position-canceled.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    ClickPropertyField(window, handles[1], 1, 2);
                    [(id<NSTextInputClient>)window.contentView insertText:@"25"
                        replacementRange:NSMakeRange(NSNotFound, 0)];
                    break;
                case 12:
                    if (!Validate(window, directory, @"actor-rotation-preview.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    ClickPropertyField(window, handles[1], 2, 0);
                    [(id<NSTextInputClient>)window.contentView insertText:@"0.45"
                        replacementRange:NSMakeRange(NSNotFound, 0)];
                    break;
                case 13:
                    if (!Validate(window, directory, @"actor-scale-preview.png", handles))
                    {
                        break;
                    }

                    ++stage;
                    [timer invalidate];
                    [window performClose:nil];
                    break;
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
        if (result != 0 || stage != 14)
        {
            return 1;
        }
        std::puts("MACOS_EDITOR_PASS: production launch, dock tabs, splitters, Actor transform edits, scene triangle, FPS, resize, suspend/restore, close.");
        return 0;
    }
}
