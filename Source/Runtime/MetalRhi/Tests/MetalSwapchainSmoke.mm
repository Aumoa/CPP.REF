#include "PlatformApplication.h"
#include "RhiDevice.h"
#include "RhiSwapchain.h"

#import <Cocoa/Cocoa.h>
#import <QuartzCore/CAMetalLayer.h>
#include <iostream>
#include <stdexcept>

namespace
{
    constexpr std::array<float, 4> kRed
    {
        1, 0, 0, 1,
    };
    constexpr std::array<float, 4> kGreen
    {
        0, 1, 0, 1,
    };
    constexpr std::array<float, 4> kBlue
    {
        0, 0, 1, 1,
    };

    void Require(bool condition, const char* message)
    {
        if (!condition)
        {
            throw std::runtime_error(message);
        }
    }

    template<typename Action>
    void RequireRejected(Action action)
    {
        try
        {
            action();
        }
        catch (const std::logic_error&)
        {
            return;
        }

        throw std::runtime_error("Invalid swapchain operation was accepted.");
    }

    void Pump(libe::PlatformApplication& application)
    {
        const auto end = [NSDate dateWithTimeIntervalSinceNow:0.25];
        while ([end timeIntervalSinceNow] > 0)
        {
            application.PollEvents();
            application.TakeEvents();
            [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
        }
    }

    void Capture(NSWindow* window, NSString* directory, NSString* name, int channel)
    {
        if (directory == nil)
        {
            return;
        }

        NSString* path = [directory stringByAppendingPathComponent:name];
        NSTask* task = [[[NSTask alloc] init] autorelease];
        task.executableURL = [NSURL fileURLWithPath:@"/usr/sbin/screencapture"];
        task.arguments = @[@"-x", @"-l", [[NSNumber numberWithInteger:window.windowNumber] stringValue], path];
        NSError* error = nil;
        if (![task launchAndReturnError:&error])
        {
            throw std::runtime_error("Cannot launch macOS screenshot probe.");
        }

        [task waitUntilExit];
        Require(task.terminationStatus == 0, "Window pixel validation requires a successful screen capture.");

        NSBitmapImageRep* captured = [NSBitmapImageRep imageRepWithData:[NSData dataWithContentsOfFile:path]];
        Require(captured != nil, "Cannot decode window screenshot.");
        // Convert the bitmap with its embedded ICC profile before sampling channel values.
        NSBitmapImageRep* image = [captured bitmapImageRepByConvertingToColorSpace:[NSColorSpace sRGBColorSpace]
            renderingIntent:NSColorRenderingIntentRelativeColorimetric];
        Require(image != nil, "Cannot convert screenshot to sRGB.");
        NSColor* pixel = [image colorAtX:image.pixelsWide / 2 y:image.pixelsHigh / 2];
        Require(pixel != nil, "Cannot sample window screenshot.");
        const double channels[]
        {
            pixel.redComponent,
            pixel.greenComponent,
            pixel.blueComponent,
        };
        for (int index = 0; index < 3; ++index)
        {
            Require(index == channel ? channels[index] > 0.8 : channels[index] < 0.2,
                "Window pixels do not match the newly presented clear color.");
        }

        std::cout << "PIXELS_PASS: " << [path UTF8String] << '\n';
    }
}

int main(int argc, char** argv)
{
    @autoreleasepool
    {
        try
        {
            Require(argc == 1 || argc == 2, "Expected an optional screenshot output directory.");
            NSString* directory = argc == 2 ? [NSString stringWithUTF8String:argv[1]] : nil;
            if (argc == 2)
            {
                Require(directory != nil, "Screenshot directory must be UTF-8.");
                Require([[NSFileManager defaultManager] createDirectoryAtPath:directory
                    withIntermediateDirectories:YES attributes:nil error:nil], "Cannot create screenshot directory.");
            }

            libe::PlatformApplication application;
            application.OpenWindow(libe::WindowDesc
            {
                .Title = "libe Metal clear and Present",
                .Width = 640,
                .Height = 480,
            });
            Pump(application);
            auto surface = application.GetWindowSurface();
            auto* view = reinterpret_cast<NSView*>(surface.WindowHandle);
            auto* window = [view window];
            Require(window != nil && [window isVisible], "Test window is not visible.");
            [view setWantsLayer:YES];
            CALayer* originalLayer = [view layer];

            libe::RhiDevice device;
            libe::RhiSwapchain swapchain;
            swapchain.Shutdown();
            RequireRejected([&]()
            {
                swapchain.Initialize(device);
            });
            device.Initialize();
            RequireRejected([&]()
            {
                swapchain.Initialize(device);
            });
            device.Shutdown();
            device.Initialize(surface);
            swapchain.Initialize(device);
            RequireRejected([&]()
            {
                swapchain.Initialize(device);
            });
            libe::RhiSwapchain duplicate;
            RequireRejected([&]()
            {
                duplicate.Initialize(device);
            });

            CAMetalLayer* layer = (CAMetalLayer*)[view layer];
            Require([layer isKindOfClass:[CAMetalLayer class]], "Missing Metal layer.");
            Require(layer.framebufferOnly && layer.pixelFormat == MTLPixelFormatBGRA8Unorm_sRGB && layer.colorspace != nullptr,
                "Unexpected Metal presentation format.");
            const auto render = [&](const std::array<float, 4>& color)
            {
                surface = application.GetWindowSurface();
                Require(surface.Width > 0 && surface.Height > 0, "Expected drawable extent.");
                swapchain.BeginFrame(surface.Width, surface.Height, color);
                swapchain.Present();
                Require(layer.drawableSize.width == surface.Width && layer.drawableSize.height == surface.Height,
                    "Metal drawable size does not match backing pixels.");
                Pump(application);
            };

            RequireRejected([&]()
            {
                swapchain.BeginFrame(0, 0, kRed);
            });
            swapchain.BeginFrame(surface.Width, surface.Height, kRed);
            swapchain.CancelFrame();
            RequireRejected([&]()
            {
                swapchain.Present();
            });
            render(kRed);
            Capture(window, directory, @"initial-red.png", 0);

            [window setContentSize:NSMakeSize(800, 600)];
            Pump(application);
            render(kBlue);
            Capture(window, directory, @"resized-blue.png", 2);

            [window miniaturize:nil];
            Pump(application);
            Require([window isMiniaturized], "Window did not minimize.");
            Require(application.GetWindowSurface().Width == 0, "Minimized window has a drawable extent.");
            const CGSize minimizedSize = layer.drawableSize;
            // Even a caller using stale nonzero dimensions must not acquire a hidden drawable.
            swapchain.BeginFrame(32, 32, kRed);
            swapchain.Present();
            Require(CGSizeEqualToSize(layer.drawableSize, minimizedSize), "Minimized frame resized the layer.");
            [window deminiaturize:nil];
            [window makeKeyAndOrderFront:nil];
            Pump(application);
            render(kGreen);
            Capture(window, directory, @"restored-green.png", 1);

            // Swapchain state retains the native device even when its public owner shuts down.
            device.Shutdown();
            render(kGreen);
            swapchain.BeginFrame(surface.Width, surface.Height, kGreen);
            swapchain.Shutdown();
            swapchain.Shutdown();
            Require([view layer] == originalLayer && [view wantsLayer], "Previous view layer was not restored.");
            device.Initialize(application.GetWindowSurface());
            {
                libe::RhiSwapchain scoped;
                scoped.Initialize(device);
                scoped.BeginFrame(surface.Width, surface.Height, kGreen);
                scoped.Present();

                NSView* replacement = [[[NSView alloc] initWithFrame:[view frame]] autorelease];
                [window setContentView:replacement];
                RequireRejected([&]()
                {
                    scoped.BeginFrame(surface.Width, surface.Height, kGreen);
                    scoped.Present();
                });
                [window setContentView:view];
            }
            Require([view layer] == originalLayer, "RAII teardown did not detach the Metal layer.");
            std::cout << "METAL_SWAPCHAIN_PASS\n";
            return 0;
        }
        catch (const std::exception& exception)
        {
            std::cerr << exception.what() << '\n';
            return 1;
        }
    }
}
