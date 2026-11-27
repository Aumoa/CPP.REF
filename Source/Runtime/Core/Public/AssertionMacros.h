#pragma once

#include "BuildConfig.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <source_location>

namespace libe::detail
{
    inline void ReportFailure(const char* kind, const char* expression,
        std::source_location location = std::source_location::current()) noexcept
    {
        std::fprintf(stderr, "%s failed: %s (%s:%u)\n", kind, expression,
            location.file_name(), location.line());
        std::fflush(stderr);
    }

    [[noreturn]] inline void CheckFailed(const char* expression,
        std::source_location location = std::source_location::current()) noexcept
    {
        ReportFailure("check", expression, location);
        std::abort();
    }
}

#if DO_CHECK
#define check(...) (static_cast<bool>((__VA_ARGS__)) ? static_cast<void>(0) : ::libe::detail::CheckFailed(#__VA_ARGS__))
#define ensure(...) (static_cast<bool>((__VA_ARGS__)) || []() noexcept \
{ \
    static std::atomic_flag reported; \
    if (!reported.test_and_set(std::memory_order_relaxed)) \
    { \
        ::libe::detail::ReportFailure("ensure", #__VA_ARGS__); \
    } \
    return false; \
}())
#else
#define check(...) static_cast<void>(0)
#define ensure(...) static_cast<bool>((__VA_ARGS__))
#endif
