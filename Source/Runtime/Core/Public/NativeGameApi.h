#pragma once

#include "PlatformDefines.h"

// The Windows editor publishes these symbols through its normal import library.
#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#define LIBE_HOST_API __declspec(dllexport)
#else
#define LIBE_HOST_API
#endif

// The producing module defines its own <MODULE>_API as LIBE_HOST_API.
// Consumers use the host import library for out-of-line functions.
#ifndef ASSETS_API
#define ASSETS_API
#endif
#ifndef CORE_API
#define CORE_API
#endif
#ifndef COREOBJECT_API
#define COREOBJECT_API
#endif
#ifndef ENGINE_API
#define ENGINE_API
#endif
#ifndef FONT_API
#define FONT_API
#endif
#ifndef NETWORKOBJECTS_API
#define NETWORKOBJECTS_API
#endif
#ifndef NETWORKING_API
#define NETWORKING_API
#endif
#ifndef PHYSICS_API
#define PHYSICS_API
#endif
#ifndef PLATFORM_API
#define PLATFORM_API
#endif
#ifndef SLATE_API
#define SLATE_API
#endif
#ifndef SLATECORE_API
#define SLATECORE_API
#endif

// Compatibility for headers written before module-specific exports.
#define LIBE_GAME_API LIBE_HOST_API

// Host and game share the toolchain and CRT. Limit MSVC's STL-member and
// base-class ABI diagnostics to the declarations using that contract.
#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#define LIBE_BEGIN_HOST_API __pragma(warning(push)) __pragma(warning(disable: 4251 4275))
#define LIBE_END_HOST_API __pragma(warning(pop))
#else
#define LIBE_BEGIN_HOST_API
#define LIBE_END_HOST_API
#endif
