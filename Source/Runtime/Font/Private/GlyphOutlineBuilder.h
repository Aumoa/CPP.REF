#pragma once

#include "GlyphOutline.h"
#include <ft2build.h>
#include FT_OUTLINE_H
#include <exception>
#include <memory>

namespace libe
{
    std::shared_ptr<const GlyphOutline> BuildGlyphOutline(FT_Face face, uint32_t glyphIndex, uint32_t pixelHeight = 0);
}
