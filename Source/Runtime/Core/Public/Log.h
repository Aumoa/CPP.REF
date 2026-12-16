#pragma once

#include "NativeGameApi.h"
#include <string_view>

namespace libe
{
    // Safe on worker threads. Both arguments are borrowed only for this call.
    LIBE_BEGIN_HOST_API
    class CORE_API Log final
    {
    public:
        static void Info(std::u16string_view message, std::u16string_view category = u"Game") noexcept;
        static void Warning(std::u16string_view message, std::u16string_view category = u"Game") noexcept;
        static void Error(std::u16string_view message, std::u16string_view category = u"Game") noexcept;
    };
    LIBE_END_HOST_API
}
