#pragma once

#include "PlatformDefines.h"

// The Windows editor publishes these symbols through its normal import library.
#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#define LIBE_GAME_API __declspec(dllexport)
#else
#define LIBE_GAME_API
#endif
