#include "PlatformDefines.h"
#include "String_.h"

#if LIBE_SMOKE_ACTIVITY
#include "Launch.h"
#include "RhiSwapchain.h"
#include <android/log.h>
#include <stdexcept>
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

#if LIBE_SMOKE_ACTIVITY
libe::ApplicationDesc libe::GetApplicationDesc()
{
    if (!RunSmokeTest())
    {
        throw std::runtime_error("MobileSmoke failed");
    }
    __android_log_write(ANDROID_LOG_INFO, "MobileSmoke", "MobileSmoke passed");

    return ApplicationDesc
    {
        .Render = [](RhiSwapchain& swapchain, const WindowSurface& surface)
        {
            constexpr std::array<float, 4> kPortrait
            {
                0.015f, 0.32f, 0.65f, 1.0f,
            };
            constexpr std::array<float, 4> kLandscape
            {
                0.60f, 0.12f, 0.035f, 1.0f,
            };
            swapchain.BeginFrame(surface.Width, surface.Height,
                surface.Width > surface.Height ? kLandscape : kPortrait);
            swapchain.Present();
        },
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
