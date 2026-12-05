#include "TextBlock.h"
#include "Overlay.h"
#include "ListView.h"
#include "TextBox.h"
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
#include <NotoSansRegular.inc>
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
    auto sharedFont = std::make_shared<libe::FontFace>(std::as_bytes(std::span(kFontBytes)));
    const auto list = libe::MakeShared<libe::ListView>(sharedFont);
    list->SetRows(std::vector<libe::ListView::Row>
    {
        {
            libe::String(u"First"), 6,
        },
        {
            libe::String(u"Second"), 6,
        },
    });
    libe::SlateGeometry geometry
    {
        .LocalSize =
        {
            120, 44,
        },
        .Origin =
        {
            -10, 10,
        },
        .Scale = 2,
        .ClipRect =
        {
            0, 0, 150, 100,
        },
    };
    list->ArrangeGeometry(geometry);
    Require(list->HitTest(10, 20) == 0 && list->HitTest(10, 60) == 1);
    Require(!list->HitTest(-1, 20) && !list->HitTest(151, 20));
    std::vector<libe::SlateColorRect> uiDraws;
    libe::SlatePaintContext paintContext(uiDraws, geometry.ClipRect);
    list->Paint(paintContext);
    Require(!uiDraws.empty());
    for (const auto& draw : uiDraws)
    {
        Require(draw.X + draw.Width <= 150 && draw.Y + draw.Height <= 100);
    }
    const auto input = libe::MakeShared<libe::TextBox>(sharedFont, libe::String(u"Input"), 64);
    input->ArrangeGeometry(geometry);
    input->Insert(U'A');
    input->Paint(paintContext);
    auto& font = *sharedFont;
    const auto metrics = font.GetMetrics();
    const double size = 24;
    const auto a = font.GetOutline(U'A');
    const auto g = font.GetOutline(U'g');
    const auto space = font.GetOutline(U' ');
    const double lineHeight = std::max(metrics.LineHeight, metrics.Ascender - metrics.Descender) * size;
    Require(metrics.Ascender > 0 && metrics.Descender < 0 && lineHeight > 0);
    const auto text = libe::MakeShared<libe::TextBlock>(libe::String(u"AA g"), sharedFont, 24, kWhite);
    const auto parent = libe::MakeShared<libe::Overlay>();
    parent->AddChild(text);
    const auto originalSize = parent->Measure();
    parent->Arrange(libe::SlateRect
    {
        0, 0, 200, 100,
    });
    text->SetText(libe::String(u"AAAAAA"));
    Require(parent->Measure().Width > originalSize.Width);
    parent->Arrange(parent->GetBounds());
    text->SetText(libe::String(u"AA g"));
    Require(parent->Measure() == originalSize);
    const auto initialDraws = text->Paint(100, 100);
    const std::vector<libe::SlateColorRect> draws(initialDraws.begin(), initialDraws.end());
    Require(draws.size() == 3 && text->GetText() == libe::String(u"AA g"));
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
    Require(Near(text->GetSize()[0], OriginX(draws[2], size) - 100 + g->AdvanceX * size));
    Require(Near(text->GetSize()[1], lineHeight));

    // Editor labels replace missing glyphs before passing the text to the widget.
    const auto lineText = libe::TextBlock::ReplaceUnsupportedGlyphs(libe::String(u"A\r\ng\nA\rA\n"), font);
    const auto lines = libe::MakeShared<libe::TextBlock>(lineText, sharedFont, 24, kWhite);
    const auto lineDraws = lines->Paint(10, 20);
    Require(lineDraws.size() == 4 && Near(lines->GetSize()[1], 5 * lineHeight));
    for (size_t index = 0; index < lineDraws.size(); ++index)
    {
        Require(Near(OriginX(lineDraws[index], size), 10));
        Require(Near(Baseline(lineDraws[index], size), 20 + metrics.Ascender * size + index * lineHeight));
    }
    lines->Arrange(libe::SlateRect
    {
        10, 20, 200, 200,
    });
    std::vector<libe::SlateColorRect> lineWidgetDraws;
    libe::SlatePaintContext lineContext(lineWidgetDraws, lines->GetGeometry().ClipRect);
    lines->Paint(lineContext);
    Require(lineWidgetDraws.size() == lineDraws.size());
    for (size_t index = 0; index < lineWidgetDraws.size(); ++index)
    {
        Require(Near(Baseline(lineWidgetDraws[index], size), Baseline(lineDraws[index], size)));
    }

    const auto tabText = libe::TextBlock::ReplaceUnsupportedGlyphs(libe::String(u"A\t\U0010ffff"), font);
    Require(tabText.View() == u"A\t?");
    const auto tabs = libe::MakeShared<libe::TextBlock>(tabText, sharedFont, 24, kWhite);
    const auto tabDraws = tabs->Paint(0, 0);
    const double tabWidth = space->AdvanceX * size * 4;
    Require(Near(OriginX(tabDraws[1], size), (std::floor(a->AdvanceX * size / tabWidth) + 1) * tabWidth));
    const auto whitespace = libe::MakeShared<libe::TextBlock>(libe::String(u"  "), sharedFont, 24, kWhite);
    Require(whitespace->Paint(0, 0).empty());
    Require(Near(whitespace->GetSize()[0], 2 * space->AdvanceX * size));
    const auto empty = libe::MakeShared<libe::TextBlock>(libe::String(), sharedFont, 24, kWhite);
    Require(empty->Paint(0, 0).empty() && empty->GetSize()[0] == 0 && empty->GetSize()[1] == 0);

    // Fractional advances accumulate before final pixel rounding, including negative clipping.
    const auto fractional = libe::MakeShared<libe::TextBlock>(libe::String(u"AAAA"), sharedFont, 23.5f, kWhite);
    const auto fractionalDraws = fractional->Paint(-3, -4);
    Require(fractionalDraws.size() == 4 && fractionalDraws[0].X == 0);
    for (size_t index = 0; index < fractionalDraws.size(); ++index)
    {
        const double expected = -3 + index * (a->AdvanceX + font.GetKerning(a->GlyphIndex, a->GlyphIndex)) * 23.5;
        Require(Near(OriginX(fractionalDraws[index], 23.5), expected));
    }
    const auto topClipped = text->Paint(0, -20);
    Require(!topClipped.empty() && topClipped[0].Y == 0);
    Require(Near(Baseline(topClipped[0], size), -20 + metrics.Ascender * size));
    Require(fractional->Paint(-10000, -10000).empty());
    const auto edge = fractional->Paint(std::numeric_limits<int32_t>::max(), 0);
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
    Require(text->Paint(100, 100)[0].Outline == retained);
    auto transient = std::make_shared<libe::FontFace>(std::as_bytes(std::span(kFontBytes)));
    const auto survives = libe::MakeShared<libe::TextBlock>(libe::String(u"Hello!"), transient, 24, kWhite);
    transient.reset();
    Require(survives->Paint(0, 0).size() == 6);

    // Cached spans remain stable for unchanged content/origin; updates keep widget identity.
    const auto editable = libe::MakeShared<libe::TextBlock>(libe::String(u"AA"), sharedFont, 16, kWhite);
    const libe::Object* identity = editable.Get();
    Require(identity->GetType() == libe::TextBlock::StaticType());
    Require(identity->GetType()->GetBaseType() == libe::LeafWidget::StaticType());
    Require(libe::LeafWidget::StaticType()->GetBaseType() == libe::Widget::StaticType());
    Require(libe::Widget::StaticType()->GetBaseType() == libe::Object::StaticType());
    const auto cached = editable->Paint(12, 16);
    const auto* cachedData = cached.data();
    const auto cachedOutline = cached[0].Outline;
    editable->SetText(libe::String(u"AA"));
    Require(editable->Paint(12, 16).data() == cachedData);
    const auto oldSize = editable->GetSize();
    Reject([&editable]()
    {
        const char16_t invalid[]
        {
            u'A', 0xd800,
        };
        editable->SetText(libe::String(invalid, 2));
    }, "well-formed UTF-16");
    Require(editable->GetText() == libe::String(u"AA") && editable->GetSize() == oldSize);
    Require(editable->Paint(12, 16).data() == cachedData);
    Reject([&editable]()
    {
        editable->SetText(libe::String(u"A\U0010ffff"));
    }, "font does not contain");
    Require(editable->Paint(12, 16)[0].Outline == cachedOutline);
    font.ClearOutlineCache();
    editable->SetText(libe::String(u"AAA"));
    Require(editable->Paint(12, 16).size() == 3);
    Require(editable->Paint(12, 16)[0].Outline == cachedOutline);
    Require(editable->GetSize()[0] > oldSize[0] && identity == editable.Get());
    const auto translated = editable->Paint(-5, -6);
    Require(!translated.empty() && translated[0].X == 0);
    Require(Near(OriginX(translated[0], 16), -5));
    editable->SetText(libe::String());
    Require(editable->GetSize()[0] == 0 && editable->GetSize()[1] == 0);
    Require(editable->Paint(12, 16).empty());
    editable->SetText(libe::String(u"A\nA"));
    Require(editable->Paint(12, 16).size() == 2 && editable->GetSize()[1] > oldSize[1]);

    std::weak_ptr<libe::FontFace> retainedFace;
    {
        auto face = std::make_shared<libe::FontFace>(std::as_bytes(std::span(kFontBytes)));
        retainedFace = face;
        const auto retainedFont = libe::MakeShared<libe::TextBlock>(libe::String(u"A"), face, 16, kWhite);
        face.reset();
        Require(!retainedFace.expired());
        retainedFont->SetText(libe::String(u"Hello!"));
        Require(retainedFont->Paint(0, 0).size() == 6);
    }
    Require(retainedFace.expired());
    Reject([]()
    {
        const auto invalid = libe::MakeShared<libe::TextBlock>(libe::String(), nullptr, 16, kWhite);
    }, "requires a font");

    Reject([&font, &sharedFont]()
    {
        const char16_t high = 0xd800;
        const auto invalid = libe::MakeShared<libe::TextBlock>(libe::String(&high, 1), sharedFont, 24, kWhite);
    }, "well-formed UTF-16");
    Reject([&font, &sharedFont]()
    {
        const char16_t low = 0xdc00;
        const auto invalid = libe::MakeShared<libe::TextBlock>(libe::String(&low, 1), sharedFont, 24, kWhite);
    }, "well-formed UTF-16");
    // A valid pair must reach scalar lookup rather than being sent as two surrogate code units.
    Reject([&font, &sharedFont]()
    {
        const auto missing = libe::MakeShared<libe::TextBlock>(libe::String(u"\U0010ffff"), sharedFont, 24, kWhite);
    }, "font does not contain");
    const char16_t data[]
    {
        u'A', 0, u'A',
    };
    if (font.HasGlyph(U'\0'))
    {
        const auto embeddedNull = libe::MakeShared<libe::TextBlock>(libe::String(data, 3), sharedFont, 24, kWhite);
        Require(embeddedNull->GetText() == libe::String(data, 3));
        Require(embeddedNull->GetSize()[0] >= 2 * a->AdvanceX * size);
    }
    else
    {
        Reject([&sharedFont, &data]()
        {
            const auto embeddedNull = libe::MakeShared<libe::TextBlock>(libe::String(data, 3), sharedFont, 24, kWhite);
        }, "font does not contain");
    }
    Reject([&font, &sharedFont]()
    {
        const auto invalid = libe::MakeShared<libe::TextBlock>(libe::String(), sharedFont, 0, kWhite);
    }, "pixel height");
    Reject([&font, &sharedFont]()
    {
        const auto invalid = libe::MakeShared<libe::TextBlock>(libe::String(), sharedFont, std::numeric_limits<float>::quiet_NaN(), kWhite);
    }, "pixel height");
    Reject([&font, &sharedFont]()
    {
        const auto invalid = libe::MakeShared<libe::TextBlock>(libe::String(), sharedFont, 24, std::array<float, 4>
        {
            1, 1, 1, std::numeric_limits<float>::infinity(),
        });
    }, "color");
    Reject([&font, &sharedFont]()
    {
        font.GetKerning(std::numeric_limits<uint32_t>::max(), 1);
    }, "indices");
    std::cout << "TextBlock checks passed.\n";
}

#if defined(LIBE_TEST_SUITE)
int RunTextBlockTests()
#else
int main()
#endif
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
