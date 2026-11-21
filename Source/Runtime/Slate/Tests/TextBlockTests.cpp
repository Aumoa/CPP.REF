#include "TextBlock.h"
#include "FontFace.h"
#include "SlateNullRenderer.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <iostream>
#include <limits>
#include <source_location>
#include <stdexcept>

namespace
{
    constexpr uint8_t kFontBytes[]
    {
#include <AbelRegular.inc>
    };
    const std::array<float, 4> kWhite
    {
        1, 1, 1, 1,
    };

    void Require(bool condition, std::source_location location = std::source_location::current())
    {
        if (!condition)
        {
            throw std::runtime_error(std::format("TextBlock check failed at line {}.", location.line()));
        }
    }

    bool Near(double left, double right)
    {
        return std::abs(left - right) < 0.001;
    }

    double OriginX(const libe::SlateColorRect& rect, double size)
    {
        return rect.X - rect.SourceBounds[0] * size;
    }

    double Baseline(const libe::SlateColorRect& rect, double size)
    {
        return rect.Y - rect.SourceBounds[1] * size;
    }

    template<typename Action>
    void Reject(Action action, const char* message)
    {
        bool rejected = false;
        try
        {
            action();
        }
        catch (const std::invalid_argument& error)
        {
            rejected = std::string_view(error.what()).find(message) != std::string_view::npos;
        }
        Require(rejected);
    }
}

void RunChecks()
{
    libe::FontFace font(std::as_bytes(std::span(kFontBytes)));
    const auto metrics = font.GetMetrics();
    const double size = 24;
    const auto a = font.GetOutline(U'A');
    const auto g = font.GetOutline(U'g');
    const auto space = font.GetOutline(U' ');
    const double lineHeight = std::max(metrics.LineHeight, metrics.Ascender - metrics.Descender) * size;
    Require(metrics.Ascender > 0 && metrics.Descender < 0 && lineHeight > 0);
    const libe::TextBlock text(libe::String(u"AA g"), font, 24, kWhite);
    const auto draws = text.Paint(100, 100);
    Require(draws.size() == 3 && text.GetText() == libe::String(u"AA g"));
    Require(draws[0].Outline == draws[1].Outline && draws[0].Outline == a);
    const double aa = font.GetKerning(a->GlyphIndex, a->GlyphIndex) * size;
    Require(Near(OriginX(draws[0], size), 100));
    Require(Near(OriginX(draws[1], size), 100 + a->AdvanceX * size + aa));
    const double spaceKerning = (font.GetKerning(a->GlyphIndex, space->GlyphIndex) +
        font.GetKerning(space->GlyphIndex, g->GlyphIndex)) * size;
    Require(Near(OriginX(draws[2], size), 100 + (2 * a->AdvanceX + space->AdvanceX) * size + aa + spaceKerning));
    Require(Near(Baseline(draws[0], size), 100 + metrics.Ascender * size));
    Require(Near(Baseline(draws[0], size), Baseline(draws[2], size)));
    Require(draws[2].Y + draws[2].Height > Baseline(draws[2], size));
    Require(Near(text.GetSize()[0], OriginX(draws[2], size) - 100 + g->AdvanceX * size));
    Require(Near(text.GetSize()[1], lineHeight));

    const libe::TextBlock lines(libe::String(u"A\r\ng\nA\rA\n"), font, 24, kWhite);
    const auto lineDraws = lines.Paint(10, 20);
    Require(lineDraws.size() == 4 && Near(lines.GetSize()[1], 5 * lineHeight));
    for (size_t index = 0; index < lineDraws.size(); ++index)
    {
        Require(Near(OriginX(lineDraws[index], size), 10));
        Require(Near(Baseline(lineDraws[index], size), 20 + metrics.Ascender * size + index * lineHeight));
    }
    const libe::TextBlock tabs(libe::String(u"A\tA"), font, 24, kWhite);
    const auto tabDraws = tabs.Paint(0, 0);
    const double tabWidth = space->AdvanceX * size * 4;
    Require(Near(OriginX(tabDraws[1], size), (std::floor(a->AdvanceX * size / tabWidth) + 1) * tabWidth));
    const libe::TextBlock whitespace(libe::String(u"  "), font, 24, kWhite);
    Require(whitespace.Paint(0, 0).empty());
    Require(Near(whitespace.GetSize()[0], 2 * space->AdvanceX * size));
    const libe::TextBlock empty(libe::String(), font, 24, kWhite);
    Require(empty.Paint(0, 0).empty() && empty.GetSize()[0] == 0 && empty.GetSize()[1] == 0);

    // Fractional advances accumulate before final pixel rounding, including negative clipping.
    const libe::TextBlock fractional(libe::String(u"AAAA"), font, 23.5f, kWhite);
    const auto fractionalDraws = fractional.Paint(-3, -4);
    Require(fractionalDraws.size() == 4 && fractionalDraws[0].X == 0);
    for (size_t index = 0; index < fractionalDraws.size(); ++index)
    {
        const double expected = -3 + index * (a->AdvanceX + font.GetKerning(a->GlyphIndex, a->GlyphIndex)) * 23.5;
        Require(Near(OriginX(fractionalDraws[index], 23.5), expected));
    }
    const auto topClipped = text.Paint(0, -20);
    Require(!topClipped.empty() && topClipped[0].Y == 0);
    Require(Near(Baseline(topClipped[0], size), -20 + metrics.Ascender * size));
    Require(fractional.Paint(-10000, -10000).empty());
    const auto edge = fractional.Paint(std::numeric_limits<int32_t>::max(), 0);
    for (const auto& rect : edge)
    {
        Require(rect.X + rect.Width <= static_cast<uint32_t>(std::numeric_limits<int32_t>::max()));
        Require(rect.Width > 0);
    }

    libe::SlateNullRenderer renderer;
    renderer.Record(nullptr, 128, 128, draws);
    Require(!renderer.GetPreparedDraws().empty());
    const auto retained = draws[0].Outline;
    font.ClearOutlineCache();
    Require(text.Paint(100, 100)[0].Outline == retained);
    auto transient = std::make_unique<libe::FontFace>(std::as_bytes(std::span(kFontBytes)));
    const libe::TextBlock survives(libe::String(u"Hello!"), *transient, 24, kWhite);
    transient.reset();
    Require(survives.Paint(0, 0).size() == 6);

    Reject([&font]()
    {
        const char16_t high = 0xd800;
        libe::TextBlock invalid(libe::String(&high, 1), font, 24, kWhite);
    }, "well-formed UTF-16");
    Reject([&font]()
    {
        const char16_t low = 0xdc00;
        libe::TextBlock invalid(libe::String(&low, 1), font, 24, kWhite);
    }, "well-formed UTF-16");
    // A valid pair must reach scalar lookup rather than being sent as two surrogate code units.
    Reject([&font]()
    {
        libe::TextBlock missing(libe::String(u"\U0010ffff"), font, 24, kWhite);
    }, "font does not contain");
    Reject([&font]()
    {
        const char16_t data[]
        {
            u'A', 0, u'A',
        };
        libe::TextBlock embeddedNull(libe::String(data, 3), font, 24, kWhite);
    }, "font does not contain");
    Reject([&font]()
    {
        libe::TextBlock invalid(libe::String(), font, 0, kWhite);
    }, "pixel height");
    Reject([&font]()
    {
        libe::TextBlock invalid(libe::String(), font, std::numeric_limits<float>::quiet_NaN(), kWhite);
    }, "pixel height");
    Reject([&font]()
    {
        libe::TextBlock invalid(libe::String(), font, 24, std::array<float, 4>
        {
            1, 1, 1, std::numeric_limits<float>::infinity(),
        });
    }, "color");
    Reject([&font]()
    {
        font.GetKerning(std::numeric_limits<uint32_t>::max(), 1);
    }, "indices");
    std::cout << "TextBlock checks passed.\n";
}

int main()
{
    try
    {
        RunChecks();
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
