#pragma once
#include <freetype/config/ftoption.h>

// Use the standard spelling in C++23 (upstream also accepts this override).
#define FALL_THROUGH [[fallthrough]]

// Outline fonts only; no system compression, image, shaping or SVG dependencies.
#undef FT_CONFIG_OPTION_USE_ZLIB
#undef FT_CONFIG_OPTION_USE_LZW
#undef FT_CONFIG_OPTION_SVG
