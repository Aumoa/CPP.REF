#include "PlatformDefines.h"
#include "String_.h"

#if LIBE_SMOKE_ACTIVITY
#include <android/log.h>
#include <android/native_activity.h>
#else
#include <cstdio>
#endif

static_assert(PLATFORM_ANDROID == LIBE_EXPECT_ANDROID);
static_assert(!PLATFORM_ANDROID || (!PLATFORM_LINUX && sizeof(void*) == 8));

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
extern "C" void ANativeActivity_onCreate(ANativeActivity* activity, void*, size_t)
{
    const bool passed = RunSmokeTest();
    __android_log_write(passed ? ANDROID_LOG_INFO : ANDROID_LOG_ERROR, "MobileSmoke",
        passed ? "MobileSmoke passed" : "MobileSmoke failed");
    ANativeActivity_finish(activity);
}
#else
int main()
{
    const bool passed = RunSmokeTest();
    std::puts(passed ? "MobileSmoke passed" : "MobileSmoke failed");
    return passed ? 0 : 1;
}
#endif
