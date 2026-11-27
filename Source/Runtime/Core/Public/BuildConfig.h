#pragma once

// BuildTool provides these values; standalone consumers may override the defaults.
#ifndef LIBE_BUILD_DEBUG
#if defined(NDEBUG)
#define LIBE_BUILD_DEBUG 0
#else
#define LIBE_BUILD_DEBUG 1
#endif
#endif
#ifndef LIBE_BUILD_RELEASE
#define LIBE_BUILD_RELEASE (!LIBE_BUILD_DEBUG)
#endif
#ifndef LIBE_EDITOR
#define LIBE_EDITOR 0
#endif
#ifndef DO_CHECK
#define DO_CHECK LIBE_BUILD_DEBUG
#endif
