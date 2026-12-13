#include "PlatformDefines.h"
#include "String_.h"

#if LIBE_SMOKE_APP
#include "Launch.h"
#include "RhiSwapchain.h"
#include "TriangleVertex.generated.h"
#include "TrianglePixel.generated.h"
#include <algorithm>
#include <chrono>
#include <cmath>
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
    libe::RenderFrame CreateRenderer(libe::RhiDevice& device)
    {
        using namespace libe;
        using Clock = std::chrono::steady_clock;
        auto pipeline = std::make_shared<RhiPipeline>();
        pipeline->Initialize(device, RhiPipelineDesc
        {
            .VertexShader = std::as_bytes(std::span(shaders::kTriangleVertex)),
            .PixelShader = std::as_bytes(std::span(shaders::kTrianglePixel)),
        });

        return [pipeline, start = Clock::now()](RhiSwapchain& swapchain, const WindowSurface& surface)
        {
            constexpr std::array<float, 4> kPortrait
            {
                0.015f, 0.32f, 0.65f, 1.0f,
            };
            constexpr std::array<float, 4> kLandscape
            {
                0.60f, 0.12f, 0.035f, 1.0f,
            };
            const auto seconds = std::chrono::duration<double>(Clock::now() - start).count();
            const auto angleRadians = seconds * 0.8;
            const auto side = static_cast<float>(std::min(surface.Width, surface.Height));

            swapchain.BeginFrame(surface.Width, surface.Height,
                surface.Width > surface.Height ? kLandscape : kPortrait);
            swapchain.Draw(RhiDrawCommand
            {
                .Pipeline = pipeline,
                .Constants =
                {
                    static_cast<float>(std::cos(angleRadians)), static_cast<float>(std::sin(angleRadians)),
                    side / surface.Width, side / surface.Height,
                },
                .ConstantCount = 4,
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
