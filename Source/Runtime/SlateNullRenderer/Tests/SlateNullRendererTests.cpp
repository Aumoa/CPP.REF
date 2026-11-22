#include "SlateNullRenderer.h"
#include "GlyphOutline.h"
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace
{
    void Require(bool condition)
    {
        if (!condition)
        {
            throw std::runtime_error("Slate null renderer check failed.");
        }
    }
}

#if defined(LIBE_TEST_SUITE)
int RunSlateNullRendererTests()
#else
int main()
#endif
{
    static_assert(std::is_base_of_v<libe::Renderer, libe::SlateRenderer>);
    static_assert(std::is_abstract_v<libe::SlateRenderer>);
    libe::SlateNullRenderer renderer;
    libe::SlateRenderer& contract = renderer;
    const std::array<libe::SlateColorRect, 3> rectangles
    {
        libe::SlateColorRect
        {
            .X = 50, .Y = 25, .Width = 80, .Height = 100,
            .Color =
            {
                1.0f, 0.5f, 0.25f, 0.5f,
            },
        },
        libe::SlateColorRect
        {
            .X = 100, .Y = 0, .Width = 1, .Height = 1,
            .Color =
            {
            },
        },
        libe::SlateColorRect
        {
            .X = 0, .Y = 0, .Width = 20, .Height = 10,
            .Color =
            {
                0.0f, 1.0f, 0.0f, 1.0f,
            },
        },
    };
    contract.Record(nullptr, 100, 50, rectangles);
    const auto draws = renderer.GetPreparedDraws();
    Require(draws.size() == 2);
    Require(draws[0].Constants[8] == 0.0f && draws[0].Constants[9] == 0.0f);
    Require(std::abs(draws[0].Constants[10] - 0.625f) < 0.0001f);
    Require(std::abs(draws[0].Constants[11] - 0.25f) < 0.0001f);
    Require(draws[0].Constants[0] == 0.0f && draws[0].Constants[1] == 0.0f);
    Require(draws[0].Constants[2] == 1.0f && draws[0].Constants[3] == -1.0f);
    Require(draws[0].Constants[7] == 0.5f && draws[1].Constants[5] == 1.0f);
    contract.Record(nullptr, 0, 50, rectangles);
    Require(renderer.GetPreparedDraws().empty());

    auto invalid = rectangles;
    invalid[0].Color[0] = std::numeric_limits<float>::infinity();
    bool rejected = false;
    try
    {
        contract.Record(nullptr, 100, 50, invalid);
    }
    catch (const std::invalid_argument&)
    {
        rejected = true;
    }
    Require(rejected);
    contract.Record(nullptr, 100, 50, rectangles);
    auto outline = std::make_shared<libe::GlyphOutline>();
    outline->Curves.push_back(libe::GlyphCurve
    {
        .Start =
        {
            0, 0,
        },
        .Control =
        {
            0.5f, 0.5f,
        },
        .End =
        {
            1, 1,
        },
    });
    const std::array<libe::SlateColorRect, 1> glyphRectangles
    {
        libe::SlateColorRect
        {
            .X = 90,
            .Y = 0,
            .Width = 20,
            .Height = 20,
            .Color =
            {
                1, 1, 1, 1,
            },
            .Outline = outline,
            .SourceBounds =
            {
                -1, -2, 1, 2,
            },
        },
    };
    contract.Record(nullptr, 100, 50, glyphRectangles);
    const auto glyphDraws = renderer.GetPreparedDraws();
    Require(glyphDraws.size() == 1 && glyphDraws[0].Outline == outline && !glyphDraws[0].Texture);
    Require(glyphDraws[0].Constants[8] == -1 && glyphDraws[0].Constants[10] == 0);
    Require(glyphDraws[0].Constants[9] == -2 && glyphDraws[0].Constants[11] == 2);
    outline->Curves.clear();
    contract.Record(nullptr, 100, 50, glyphRectangles);
    Require(renderer.GetPreparedDraws().empty());
    contract.Shutdown();
    Require(renderer.GetPreparedDraws().empty());
    std::cout << "Slate null renderer checks passed.\n";
    return 0;
}
