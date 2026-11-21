#include "PlatformApplication.h"
#include "RhiDevice.h"
#include "RhiPipeline.h"
#include "RhiSwapchain.h"
#include "RhiTexture.h"
#include "MetalTriangleLibrary.h"

#import <Cocoa/Cocoa.h>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace
{
    constexpr std::array<float, 4> kBackground
    {
        0.05f, 0.1f, 0.2f, 1,
    };
    constexpr libe::RhiVertex kVertices[]
    {
        {
            {
                5, 5, 0.5f,
            },
            {
                0, 0, 0,
            },
        },
        {
            {
                6, 5, 0.5f,
            },
            {
                0, 0, 0,
            },
        },
        {
            {
                5, 6, 0.5f,
            },
            {
                0, 0, 0,
            },
        },
        {
            {
                -0.8f, -0.7f, 0.5f,
            },
            {
                1, 0, 0,
            },
        },
        {
            {
                0, 0.8f, 0.5f,
            },
            {
                0, 1, 0,
            },
        },
        {
            {
                0.8f, -0.7f, 0.5f,
            },
            {
                0, 0, 1,
            },
        },
    };

    void Require(bool condition, const char* message)
    {
        if (!condition)
        {
            throw std::runtime_error(message);
        }
    }

    double ToSrgb(double linear)
    {
        return linear <= 0.0031308 ? 12.92 * linear : 1.055 * std::pow(linear, 1.0 / 2.4) - 0.055;
    }

    template<typename Action>
    void RequireRejected(Action action)
    {
        try
        {
            action();
        }
        catch (const std::exception&)
        {
            return;
        }

        throw std::runtime_error("Invalid Metal pipeline operation was accepted.");
    }

    void Pump(libe::PlatformApplication& application)
    {
        const auto end = [NSDate dateWithTimeIntervalSinceNow:0.3];
        while ([end timeIntervalSinceNow] > 0)
        {
            application.PollEvents();
            application.TakeEvents();
            [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
        }
    }

    void Capture(NSWindow* window, NSString* directory, NSString* name)
    {
        if (directory == nil)
        {
            return;
        }

        NSString* path = [directory stringByAppendingPathComponent:name];
        NSTask* task = [[[NSTask alloc] init] autorelease];
        task.executableURL = [NSURL fileURLWithPath:@"/usr/sbin/screencapture"];
        task.arguments = @[@"-x", @"-o", @"-l", [[NSNumber numberWithInteger:window.windowNumber] stringValue], path];
        NSError* error = nil;
        Require([task launchAndReturnError:&error], "Cannot launch screenshot probe.");
        [task waitUntilExit];
        Require(task.terminationStatus == 0, "Window pixel validation requires successful screen capture.");
        NSBitmapImageRep* captured = [NSBitmapImageRep imageRepWithData:[NSData dataWithContentsOfFile:path]];
        Require(captured != nil, "Cannot decode window screenshot.");
        // Convert the bitmap with its embedded ICC profile before sampling channel values.
        NSBitmapImageRep* image = [captured bitmapImageRepByConvertingToColorSpace:[NSColorSpace sRGBColorSpace]
            renderingIntent:NSColorRenderingIntentRelativeColorimetric];
        Require(image != nil, "Cannot convert screenshot to sRGB.");
        const NSRect frame = window.frame;
        const NSRect content = [window contentRectForFrameRect:frame];
        const auto sample = [&](double x, double y, double red, double green, double blue)
        {
            const NSInteger pixelX = static_cast<NSInteger>(x * content.size.width * image.pixelsWide / frame.size.width);
            const NSInteger pixelY = static_cast<NSInteger>((frame.size.height - content.size.height + y * content.size.height) *
                image.pixelsHigh / frame.size.height);
            NSColor* color = [image colorAtX:pixelX y:pixelY];
            Require(color != nil, "Cannot sample triangle screenshot.");
            if (std::abs(color.redComponent - ToSrgb(red)) > 0.12 || std::abs(color.greenComponent - ToSrgb(green)) > 0.12 ||
                std::abs(color.blueComponent - ToSrgb(blue)) > 0.12)
            {
                std::fprintf(stderr, "Pixel at %.3f,%.3f: %.3f %.3f %.3f; expected %.3f %.3f %.3f\n",
                    x, y, color.redComponent, color.greenComponent, color.blueComponent, ToSrgb(red), ToSrgb(green), ToSrgb(blue));
                throw std::runtime_error("Triangle window pixels do not match reference.");
            }
        };
        // Reference row-vector transform: scale (.8,.75), translation (.1,-.05).
        const auto triangle = [&](double red, double green, double blue)
        {
            const double x = (-0.8 * red + 0.8 * blue) * 0.8 + 0.1;
            const double y = (-0.7 * red + 0.8 * green - 0.7 * blue) * 0.75 - 0.05;
            sample((x + 1) / 2, (1 - y) / 2, red, green, blue);
        };
        sample(0.9, 0.1, 0.05, 0.1, 0.2);
        sample(0.1, 0.1, 0.525, 0.05, 0.1); // Half-alpha procedural red overlay.
        triangle(0.8, 0.1, 0.1);
        triangle(0.1, 0.8, 0.1);
        triangle(0.1, 0.1, 0.8);
        triangle(1.0 / 3, 1.0 / 3, 1.0 / 3);
        // Only the bottom-right texel was updated after Draw, before Present.
        sample(0.78125, 0.78125, 1, 0, 0);
        sample(0.84375, 0.78125, 0, 1, 0);
        sample(0.78125, 0.84375, 0, 0, 1);
        sample(0.84375, 0.84375, 128.0 / 255, 64.0 / 255, 32.0 / 255);
        std::printf("TRIANGLE_PIXELS_PASS: %s\n", [path UTF8String]);
    }
}

int main(int argc, char** argv)
{
    @autoreleasepool
    {
        try
        {
            Require(argc == 1 || argc == 2, "Expected optional screenshot directory.");
            NSString* directory = argc == 2 ? [NSString stringWithUTF8String:argv[1]] : nil;
            if (argc == 2)
            {
                Require(directory != nil && [[NSFileManager defaultManager] createDirectoryAtPath:directory
                    withIntermediateDirectories:YES attributes:nil error:nil], "Cannot create screenshot directory.");
            }

            libe::PlatformApplication application;
            application.OpenWindow(libe::WindowDesc
            {
                .Title = "libe Metal triangle",
                .Width = 640,
                .Height = 480,
            });
            Pump(application);
            auto surface = application.GetWindowSurface();
            auto* window = [reinterpret_cast<NSView*>(surface.WindowHandle) window];
            Require(window != nil && window.isVisible, "Triangle window is not visible.");
            libe::RhiDevice device;
            libe::RhiSwapchain swapchain;
            const auto library = std::as_bytes(std::span(libe::shaders::kMetalTriangleLibrary));
            const libe::RhiPipelineDesc desc
            {
                .Vertices = kVertices,
                .VertexShader = library,
                .PixelShader = library,
            };
            auto pipeline = std::make_shared<libe::RhiPipeline>();
            RequireRejected([&]()
            {
                pipeline->Initialize(device, desc);
            });
            device.Initialize(surface);
            auto invalid = desc;
            invalid.PixelEntryPoint = "MissingMain";
            RequireRejected([&]()
            {
                pipeline->Initialize(device, invalid);
            });
            invalid = desc;
            invalid.VertexEntryPoint = "PixelMain";
            RequireRejected([&]()
            {
                pipeline->Initialize(device, invalid);
            });
            pipeline->Initialize(device, desc); // Failed initialization remains reusable.
            RequireRejected([&]()
            {
                pipeline->Initialize(device, desc);
            });
            auto blend = std::make_shared<libe::RhiPipeline>();
            blend->Initialize(device, libe::RhiPipelineDesc
            {
                .VertexShader = library,
                .PixelShader = library,
                .AlphaBlend = true,
                .VertexEntryPoint = "ProceduralMain",
                .PixelEntryPoint = "BlendMain",
            });
            auto imagePipeline = std::make_shared<libe::RhiPipeline>();
            imagePipeline->Initialize(device, libe::RhiPipelineDesc
            {
                .VertexShader = library,
                .PixelShader = library,
                .SamplesTexture = true,
                .VertexEntryPoint = "ImageMain",
                .PixelEntryPoint = "ImagePixelMain",
            });
            std::array<uint8_t, 16> pixels
            {
                255, 0, 0, 255, 0, 255, 0, 255,
                0, 0, 255, 255, 255, 255, 255, 255,
            };
            auto texture = std::make_shared<libe::RhiTexture>();
            texture->Initialize(device, libe::RhiTextureDesc
            {
                .Width = 2,
                .Height = 2,
                .Pixels = std::as_bytes(std::span(pixels)),
            });
            pixels.fill(0); // Initialize must consume its input synchronously.
            swapchain.Initialize(device);
            libe::RhiDrawCommand draw
            {
                .Pipeline = pipeline,
                .Constants =
                {
                    0.8f, 0, 0, 0,
                    0, 0.75f, 0, 0,
                    0, 0, 1, 0,
                    0.1f, -0.05f, 0, 1,
                },
                .ConstantCount = 16,
                .FirstVertex = 3,
                .VertexCount = 3,
                .Viewport =
                {
                    0, 0, surface.Width, surface.Height,
                },
            };
            const auto render = [&]()
            {
                surface = application.GetWindowSurface();
                draw.Viewport = libe::RhiViewport
                {
                    0, 0, surface.Width, surface.Height,
                };
                swapchain.BeginFrame(surface.Width, surface.Height, kBackground);
                swapchain.Draw(draw);
                swapchain.Draw(libe::RhiDrawCommand
                {
                    .Pipeline = blend,
                    .Constants =
                    {
                    },
                    .ConstantCount = 0,
                    .FirstVertex = 3,
                    .VertexCount = 3,
                    .Viewport =
                    {
                        surface.Width / 16, surface.Height / 16, surface.Width / 8, surface.Height / 8,
                    },
                });
                swapchain.Draw(libe::RhiDrawCommand
                {
                    .Pipeline = imagePipeline,
                    .FirstVertex = 3,
                    .VertexCount = 3,
                    .Viewport =
                    {
                        surface.Width * 3 / 4, surface.Height * 3 / 4, surface.Width / 8, surface.Height / 8,
                    },
                    .Texture = texture,
                });
                std::array<uint8_t, 4> update
                {
                    128, 64, 32, 255,
                };
                texture->Update(libe::RhiTextureRegion
                {
                    .X = 1,
                    .Y = 1,
                    .Width = 1,
                    .Height = 1,
                    .Pixels = std::as_bytes(std::span(update)),
                });
                update.fill(0); // Update must also consume input before returning.
                swapchain.Present();
                Pump(application);
            };
            render();
            Capture(window, directory, @"initial.png");
            [window setContentSize:NSMakeSize(800, 600)];
            Pump(application);
            render();
            Capture(window, directory, @"resized.png");
            [window miniaturize:nil];
            Pump(application);
            Require(application.GetWindowSurface().Width == 0, "Window did not minimize.");
            [window deminiaturize:nil];
            [window makeKeyAndOrderFront:nil];
            Pump(application);
            render();
            Capture(window, directory, @"restored.png");

            libe::RhiDevice other;
            other.Initialize(surface);
            auto foreign = std::make_shared<libe::RhiPipeline>();
            foreign->Initialize(other, desc);
            swapchain.BeginFrame(surface.Width, surface.Height, kBackground);
            auto rejectedDraw = draw;
            rejectedDraw.Pipeline = foreign;
            RequireRejected([&]()
            {
                swapchain.Draw(rejectedDraw);
            });
            rejectedDraw = draw;
            rejectedDraw.FirstVertex = 5;
            RequireRejected([&]()
            {
                swapchain.Draw(rejectedDraw);
            });
            swapchain.CancelFrame();

            for (int iteration = 0; iteration < 2; ++iteration)
            {
                const bool cancel = iteration == 1;
                auto owned = std::make_shared<libe::RhiPipeline>();
                owned->Initialize(device, desc);
                std::weak_ptr<libe::RhiPipeline> weak = owned;
                auto retainedDraw = draw;
                retainedDraw.Pipeline = owned;
                swapchain.BeginFrame(surface.Width, surface.Height, kBackground);
                swapchain.Draw(retainedDraw);
                retainedDraw.Pipeline.reset();
                owned.reset();
                Require(!weak.expired(), "Recorded command did not retain pipeline.");
                if (cancel)
                {
                    swapchain.CancelFrame();
                }
                else
                {
                    swapchain.Present();
                }
                Require(weak.expired(), "Completed/cancelled frame retained pipeline.");
            }

            swapchain.Shutdown();
            swapchain.Initialize(device);
            render(); // Same format: existing pipelines survive swapchain recreation.
            device.Shutdown();
            render(); // Pipeline and swapchain both retain the native device.
            std::puts("METAL_TRIANGLE_PASS");
            return 0;
        }
        catch (const std::exception& exception)
        {
            std::fprintf(stderr, "%s\n", exception.what());
            return 1;
        }
    }
}
