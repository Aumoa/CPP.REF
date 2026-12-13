#include "PlatformDefines.h"
#include "String_.h"

#include <cstdio>

static_assert(PLATFORM_ANDROID == LIBE_EXPECT_ANDROID);
static_assert(!PLATFORM_ANDROID || (!PLATFORM_LINUX && sizeof(void*) == 8));

int main()
{
    const auto message = libe::String::Format(u" MobileSmoke {} ", sizeof(void*) * 8);
    if (message.Trim().View() != u"MobileSmoke 64")
    {
        std::puts("MobileSmoke failed");
        return 1;
    }

    std::puts("MobileSmoke passed");
    return 0;
}
