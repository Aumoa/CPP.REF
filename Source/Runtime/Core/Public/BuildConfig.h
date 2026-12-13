#pragma once

// BuildTool provides these values; standalone consumers may override the defaults.
#ifndef LIBE_BUILD_DEVELOPMENT
#define LIBE_BUILD_DEVELOPMENT 0
#endif
#ifndef LIBE_BUILD_DEBUG
#if defined(NDEBUG) || LIBE_BUILD_DEVELOPMENT
#define LIBE_BUILD_DEBUG 0
#else
#define LIBE_BUILD_DEBUG 1
#endif
#endif
#ifndef LIBE_BUILD_DEBUG_GAME
#define LIBE_BUILD_DEBUG_GAME 0
#endif
#ifndef LIBE_BUILD_RELEASE
#define LIBE_BUILD_RELEASE (!LIBE_BUILD_DEBUG && !LIBE_BUILD_DEVELOPMENT)
#endif
#ifndef LIBE_EDITOR
#define LIBE_EDITOR 0
#endif
#ifndef LIBE_SERVER
#define LIBE_SERVER 0
#endif
#ifndef LIBE_WITH_TOON_RENDERING
#define LIBE_WITH_TOON_RENDERING 0
#endif
#ifndef LIBE_WITH_ENGINE
#define LIBE_WITH_ENGINE 0
#endif
#ifndef DO_CHECK
#define DO_CHECK (LIBE_BUILD_DEBUG || LIBE_BUILD_DEVELOPMENT)
#endif
