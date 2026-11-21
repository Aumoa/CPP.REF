#pragma once

#include "GlyphOutline.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace libe
{
    // Two RGBA32Float texels, shared with SlateGlyph.hlsl. Reorienting Y leaves
    // the contour's original winding direction in Range[3]. No bitmap data.
    struct GlyphCurveData
    {
        // Quadratic X coefficients a,b,c and normalized Y control k in [0,1].
        std::array<float, 4> Polynomial;
        // Minimum Y, maximum Y, inverse Y extent, original direction (+1/-1).
        std::array<float, 4> Range;
    };

    inline GlyphCurveData PrepareGlyphCurve(const GlyphCurve& curve)
    {
        for (const auto& point :
        {
            curve.Start, curve.Control, curve.End,
        })
        {
            if (!std::isfinite(point[0]) || !std::isfinite(point[1]))
            {
                throw std::invalid_argument("Glyph curve coordinates must be finite.");
            }
        }

        const bool isReversed = curve.Start[1] > curve.End[1];
        const auto& start = isReversed ? curve.End : curve.Start;
        const auto& end = isReversed ? curve.Start : curve.End;
        const double height = static_cast<double>(end[1]) - start[1];
        if (height <= 0)
        {
            throw std::invalid_argument("A glyph crossing curve must have nonzero Y extent.");
        }
        // Splitting extrema can round the control by one float ulp past an endpoint.
        // Clamp that phase to [0,1]; authored glyph curves must be Y-monotone.
        const auto k = static_cast<float>(std::clamp((curve.Control[1] - start[1]) / height, 0.0, 1.0));
        const GlyphCurveData result
        {
            .Polynomial =
            {
                static_cast<float>(static_cast<double>(start[0]) - 2.0 * curve.Control[0] + end[0]),
                static_cast<float>(2.0 * (static_cast<double>(curve.Control[0]) - start[0])),
                start[0], k,
            },
            .Range =
            {
                start[1], end[1], static_cast<float>(1.0 / height), isReversed ? -1.0f : 1.0f,
            },
        };
        for (const auto value : result.Polynomial)
        {
            if (!std::isfinite(value))
            {
                throw std::invalid_argument("Glyph polynomial exceeds the float data range.");
            }
        }
        if (!std::isfinite(result.Range[2]))
        {
            throw std::invalid_argument("Glyph Y extent is too small for float data.");
        }
        return result;
    }
}
