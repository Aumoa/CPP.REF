#pragma once
#include <freetype/config/ftoption.h>

// Retain the portable outline drivers and omit platform-specific HVF and optional compression or SVG.
#undef FT_CONFIG_OPTION_USE_ZLIB
#undef FT_CONFIG_OPTION_USE_LZW
#undef FT_CONFIG_OPTION_SVG
#undef FT_CONFIG_OPTION_HVF
