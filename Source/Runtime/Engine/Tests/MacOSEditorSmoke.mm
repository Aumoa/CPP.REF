#include "Launch.h"

#import <Cocoa/Cocoa.h>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <exception>
#include <stdexcept>
#include <vector>

namespace
{
    double ToSrgb(double linear)
    {
        return linear <= 0.0031308 ? 12.92 * linear : 1.055 * std::pow(linear, 1.0 / 2.4) - 0.055;
    }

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

    bool Validate(NSWindow* window, NSString* directory, NSString* name)
    {
        NSBitmapImageRep* image = Capture(window, directory, name);
        NSView* view = window.contentView;
        const NSSize extent = [view convertSizeToBacking:view.bounds.size];
        const double width = extent.width;
        const double height = extent.height;
        const double title = window.frame.size.height - view.bounds.size.height;
        const auto sample = [&](double x, double y, double red, double green, double blue, double tolerance = 0.08)
        {
            const NSInteger px = static_cast<NSInteger>(x / width * view.bounds.size.width * image.pixelsWide / window.frame.size.width);
            const NSInteger py = static_cast<NSInteger>((title + y / height * view.bounds.size.height) * image.pixelsHigh / window.frame.size.height);
            NSColor* color = [image colorAtX:px y:py];
            Require(color != nil, "Cannot sample editor screenshot.");
            if (std::abs(color.redComponent - red) > tolerance || std::abs(color.greenComponent - green) > tolerance ||
                std::abs(color.blueComponent - blue) > tolerance)
            {
                std::fprintf(stderr, "Editor pixel (%.1f,%.1f): %.3f %.3f %.3f expected %.3f %.3f %.3f\n",
                    x, y, color.redComponent, color.greenComponent, color.blueComponent, red, green, blue);
                throw std::runtime_error("Editor pixels do not match the reference frame.");
            }
        };

        sample(width * 0.9, height * 0.2, 0, 0, 0);
        sample(width * 0.1, height * 0.9, 0, 0, 0);

        // Independent row-vector model/view/projection reference, also used by the other editor probes.
        const double aspect = width / height;
        for (int dominant = 0; dominant < 3; ++dominant)
        {
            const double red = dominant == 0 ? 0.8 : 0.1;
            const double triangleGreen = dominant == 1 ? 0.8 : 0.1;
            const double blue = dominant == 2 ? 0.8 : 0.1;
            const double x = (0.5 - 0.05 / aspect) * red + (0.5 + 0.21 / aspect) * triangleGreen +
                (0.5 - 0.31 / aspect) * blue;
            const double y = 0.265 * red + 0.785 * triangleGreen + 0.785 * blue;
            sample(width * x, height * y, ToSrgb(red), ToSrgb(triangleGreen), ToSrgb(blue));
        }

        // Export unscaled sRGB client pixels for the same C# scene/FPS validator used on Windows/Linux.
        Require(!image.isPlanar && image.bitsPerSample == 8 &&
            (image.samplesPerPixel == 3 || image.samplesPerPixel == 4), "Unsupported screenshot bitmap layout.");
        const uint32_t size[]
        {
            static_cast<uint32_t>(width), static_cast<uint32_t>(height),
        };
        const NSInteger top = std::lround(title * image.pixelsHigh / window.frame.size.height);
        Require(image.pixelsWide == size[0] && image.pixelsHigh - top == size[1],
            "Screenshot does not match the drawable's backing pixel dimensions.");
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
        // A cold Debug initialization can leave the initial FPS placeholder visible at the
        // first timer callback. Poll for numeric ink rather than treating that frame as final.
        uint32_t numericRows = 0;
        for (uint32_t y = 0; y < 56; ++y)
        {
            for (uint32_t x = size[0] - 41; x < size[0] - 16; ++x)
            {
                const auto pixel = (static_cast<size_t>(y) * size[0] + x) * 3;
                if (rgb[pixel] > 128 && rgb[pixel + 1] > 128 && rgb[pixel + 2] > 128)
                {
                    ++numericRows;
                    break;
                }
            }
        }
        if (numericRows < 10)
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
        if (argc != 2)
        {
            std::fputs("Expected an editor capture directory.\n", stderr);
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
                    if (!Validate(window, directory, @"initial.png"))
                    {
                        break;
                    }

                    ++stage;
                    [window setContentSize:NSMakeSize(480, 300)];
                    break;
                case 1:
                    if (!Validate(window, directory, @"resized-small.png"))
                    {
                        break;
                    }

                    ++stage;
                    [window setContentSize:NSMakeSize(800, 500)];
                    break;
                case 2:
                    if (!Validate(window, directory, @"resized-large.png"))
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
                    if (!Validate(window, directory, @"restored.png"))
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
        const int result = libe::LaunchApplication();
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
        if (result != 0 || stage != 5)
        {
            return 1;
        }
        std::puts("MACOS_EDITOR_PASS: production launch, scene triangle, black background, FPS, resize, suspend/restore, close, exit 0.");
        return 0;
    }
}
