#include "RhiDevice.h"
#include "RhiPipeline.h"
#include "RhiOffscreenTarget.h"
#include "RhiTexture.h"
#include "MetalTriangleLibrary.generated.h"

#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace
{
    constexpr uint32_t kExtent = 256;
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

    void VerifyPixels(std::span<const uint8_t> pixels)
    {
        Require(pixels.size() == kExtent * kExtent * 4, "Unexpected triangle readback size.");
        const auto sample = [&](double x, double y, double red, double green, double blue)
        {
            const auto pixelX = static_cast<uint32_t>(x * kExtent);
            const auto pixelY = static_cast<uint32_t>(y * kExtent);
            const auto offset = (pixelY * kExtent + pixelX) * 4;
            const auto actualRed = pixels[offset] / 255.0;
            const auto actualGreen = pixels[offset + 1] / 255.0;
            const auto actualBlue = pixels[offset + 2] / 255.0;
            if (std::abs(actualRed - ToSrgb(red)) > 0.03 || std::abs(actualGreen - ToSrgb(green)) > 0.03 ||
                std::abs(actualBlue - ToSrgb(blue)) > 0.03)
            {
                std::fprintf(stderr, "Pixel at %.3f,%.3f: %.3f %.3f %.3f; expected %.3f %.3f %.3f\n",
                    x, y, actualRed, actualGreen, actualBlue, ToSrgb(red), ToSrgb(green), ToSrgb(blue));
                throw std::runtime_error("Triangle readback pixels do not match reference.");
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
        // Only the bottom-right texel was updated after Draw, before submission.
        sample(0.78125, 0.78125, 1, 0, 0);
        sample(0.84375, 0.78125, 0, 1, 0);
        sample(0.78125, 0.84375, 0, 0, 1);
        sample(0.84375, 0.84375, 128.0 / 255, 64.0 / 255, 32.0 / 255);
    }
}

int main()
{
    @autoreleasepool
    {
        try
        {
            libe::RhiDevice device;
            libe::RhiOffscreenTarget target;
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
            device.Initialize();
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
            target.Initialize(device);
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
                    0, 0, kExtent, kExtent,
                },
            };
            const auto render = [&]()
            {
                target.BeginFrame(kExtent, kExtent, kBackground);
                target.Draw(draw);
                target.Draw(libe::RhiDrawCommand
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
                        kExtent / 16, kExtent / 16, kExtent / 8, kExtent / 8,
                    },
                });
                target.Draw(libe::RhiDrawCommand
                {
                    .Pipeline = imagePipeline,
                    .FirstVertex = 3,
                    .VertexCount = 3,
                    .Viewport =
                    {
                        kExtent * 3 / 4, kExtent * 3 / 4, kExtent / 8, kExtent / 8,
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
                return target.ReadPixels();
            };
            VerifyPixels(render());

            libe::RhiDevice other;
            other.Initialize();
            auto foreign = std::make_shared<libe::RhiPipeline>();
            foreign->Initialize(other, desc);
            target.BeginFrame(kExtent, kExtent, kBackground);
            auto rejectedDraw = draw;
            rejectedDraw.Pipeline = foreign;
            RequireRejected([&]()
            {
                target.Draw(rejectedDraw);
            });
            rejectedDraw = draw;
            rejectedDraw.FirstVertex = 5;
            RequireRejected([&]()
            {
                target.Draw(rejectedDraw);
            });
            target.CancelFrame();

            for (const bool cancel : {false, true})
            {
                auto owned = std::make_shared<libe::RhiPipeline>();
                owned->Initialize(device, desc);
                std::weak_ptr<libe::RhiPipeline> weak = owned;
                auto retainedDraw = draw;
                retainedDraw.Pipeline = owned;
                target.BeginFrame(kExtent, kExtent, kBackground);
                target.Draw(retainedDraw);
                retainedDraw.Pipeline.reset();
                owned.reset();
                Require(!weak.expired(), "Recorded command did not retain pipeline.");
                if (cancel)
                {
                    target.CancelFrame();
                }
                else
                {
                    (void)target.ReadPixels();
                }
                Require(weak.expired(), "Completed or cancelled frame retained pipeline.");
            }

            device.Shutdown();
            VerifyPixels(render()); // The pipelines, texture, and target retain the device.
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
