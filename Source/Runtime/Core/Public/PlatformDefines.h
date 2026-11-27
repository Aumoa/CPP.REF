#pragma once

#if defined(_WIN32)
#define PLATFORM_WINDOWS 1
#else
#define PLATFORM_WINDOWS 0
#endif

#if defined(__ANDROID__)
#define PLATFORM_ANDROID 1
#else
#define PLATFORM_ANDROID 0
#endif

#if defined(__APPLE__)
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE
#define PLATFORM_IOS 1
#define PLATFORM_MACOS 0
#else
#define PLATFORM_IOS 0
#define PLATFORM_MACOS 1
#endif
#else
#define PLATFORM_IOS 0
#define PLATFORM_MACOS 0
#endif

#if defined(__linux__) && !PLATFORM_ANDROID
#define PLATFORM_LINUX 1
#else
#define PLATFORM_LINUX 0
#endif
