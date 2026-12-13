#include "PlatformDefines.h"
#include "String_.h"

#if LIBE_SMOKE_APP
#include "Launch.h"
#include "RhiSwapchain.h"
#include "TriangleVertex.generated.h"
#include "TrianglePixel.generated.h"
#include <algorithm>
#include <cmath>
#include <optional>
#include <stdexcept>
#endif
#if LIBE_SMOKE_APP && PLATFORM_ANDROID
#include <android/log.h>
#else
#include <cstdio>
#endif

static_assert(PLATFORM_ANDROID == LIBE_EXPECT_ANDROID);
static_assert(!PLATFORM_ANDROID || (!PLATFORM_LINUX && sizeof(void*) == 8));
static_assert(PLATFORM_IOS == LIBE_EXPECT_IOS);
#if PLATFORM_IOS
static_assert(!PLATFORM_MACOS && sizeof(void*) == 8);
static_assert(TARGET_OS_SIMULATOR == LIBE_EXPECT_SIMULATOR);
#endif

namespace
{
    bool RunSmokeTest() noexcept
    {
        try
        {
            const auto message = libe::String::Format(u" MobileSmoke {} ", sizeof(void*) * 8);
            return message.Trim().View() == u"MobileSmoke 64";
        }
        catch (...)
        {
            return false;
        }
    }
}

#if LIBE_SMOKE_APP
namespace
{
    struct Triangle
    {
        double AngleRadians = 0;
        float X = 0;
        float Y = 0;
        std::optional<uint32_t> Drag;

        void Update(const libe::MobileFrame& frame, const libe::WindowSurface& surface)
        {
            using libe::TouchPhase;
            for (const auto& touch : frame.Touches)
            {
                if (touch.Phase == TouchPhase::Began && !Drag)
                {
                    Drag = touch.Id;
                }
                if (Drag != touch.Id)
                {
                    continue;
                }

                if (touch.Phase == TouchPhase::Canceled)
                {
                    Drag.reset();
                    X = 0;
                    Y = 0;
                    continue;
                }

                X = std::clamp(2 * touch.X / surface.Width - 1, -1.0f, 1.0f);
                Y = std::clamp(1 - 2 * touch.Y / surface.Height, -1.0f, 1.0f);
                if (touch.Phase == TouchPhase::Ended)
                {
                    Drag.reset();
                }
            }

            if (!Drag)
            {
                AngleRadians += frame.DeltaSeconds * 0.8;
            }
        }
    };

    libe::RenderFrame CreateRenderer(libe::RhiDevice& device)
    {
        using namespace libe;
        auto pipeline = std::make_shared<RhiPipeline>();
        pipeline->Initialize(device, RhiPipelineDesc
        {
            .VertexShader = std::as_bytes(std::span(shaders::kTriangleVertex)),
            .PixelShader = std::as_bytes(std::span(shaders::kTrianglePixel)),
        });

        return [pipeline, triangle = Triangle{}](RhiSwapchain& swapchain, const WindowSurface& surface,
            const MobileFrame& frame) mutable
        {
            constexpr std::array<float, 4> kPortrait
            {
                0.015f, 0.32f, 0.65f, 1.0f,
            };
            constexpr std::array<float, 4> kLandscape
            {
                0.60f, 0.12f, 0.035f, 1.0f,
            };
            triangle.Update(frame, surface);
            const float side = static_cast<float>(std::min(surface.Width, surface.Height));
            // Fit the rotating triangle around the contact, down to half size near an edge.
            const float available = std::min((1 - std::abs(triangle.X)) * surface.Width,
                (1 - std::abs(triangle.Y)) * surface.Height);
            const float size = std::clamp(available / 0.84f, side * 0.5f, side);

            swapchain.BeginFrame(surface.Width, surface.Height,
                surface.Width > surface.Height ? kLandscape : kPortrait);
            swapchain.Draw(RhiDrawCommand
            {
                .Pipeline = pipeline,
                .Constants =
                {
                    static_cast<float>(std::cos(triangle.AngleRadians)),
                    static_cast<float>(std::sin(triangle.AngleRadians)),
                    size / surface.Width, size / surface.Height,
                    triangle.X, triangle.Y,
                },
                .ConstantCount = 8,
                .VertexCount = 3,
                .Viewport =
                {
                    .Width = surface.Width,
                    .Height = surface.Height,
                },
            });
            swapchain.Present();
        };
    }
}

libe::ApplicationDesc libe::GetApplicationDesc()
{
    if (!RunSmokeTest())
    {
        throw std::runtime_error("MobileSmoke failed");
    }
#if PLATFORM_ANDROID
    __android_log_write(ANDROID_LOG_INFO, "MobileSmoke", "MobileSmoke passed");
#else
    std::puts("MobileSmoke passed");
#endif

    return ApplicationDesc
    {
        .CreateRenderer = CreateRenderer,
    };
}
#else
int main()
{
    const bool passed = RunSmokeTest();
    std::puts(passed ? "MobileSmoke passed" : "MobileSmoke failed");
    return passed ? 0 : 1;
}
#endif
