#include "FontFace.h"
#include "GlyphOutlineBuilder.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <format>
#include <source_location>
#include <iostream>
#include <stdexcept>

namespace
{
    static constexpr uint8_t kFontBytes[]
    {
#include <NotoSansRegular.inc>
    };

    void Require(bool condition, std::source_location location = std::source_location::current())
    {
        if (!condition)
        {
            throw std::runtime_error(std::format("Font face check failed at line {}.", location.line()));
        }
    }

    template<typename Action>
    void RequireFailure(Action action)
    {
        bool failed = false;
        try
        {
            action();
        }
        catch (const std::exception&)
        {
            failed = true;
        }
        Require(failed);
    }
}

#if defined(LIBE_TEST_SUITE)
int RunFontFaceTests()
#else
int main()
#endif
{
    try
    {
        const auto bytes = std::as_bytes(std::span(kFontBytes));
        std::vector<std::byte> transient(bytes.begin(), bytes.end());
        libe::FontFace face(transient);
        std::ranges::fill(transient, std::byte(0));
        const auto outline = face.GetOutline(U'A');
        Require(outline == face.GetOutline(U'A'));
        Require(!outline->Curves.empty() && outline->AdvanceX > 0);
        const auto round = face.GetOutline(U'O');
        Require(std::ranges::any_of(round->Curves, [](const libe::GlyphCurve& curve)
        {
            return std::abs(curve.Control[0] - (curve.Start[0] + curve.End[0]) / 2) > 0.0001f;
        }));
        for (const auto& curve : round->Curves)
        {
            Require(curve.Control[1] >= std::min(curve.Start[1], curve.End[1]) - 0.000001f);
            Require(curve.Control[1] <= std::max(curve.Start[1], curve.End[1]) + 0.000001f);
        }
        for (uint32_t index = 0; index < round->Curves.size(); ++index)
        {
            const auto& curve = round->Curves[index];
            const float middle = (curve.Start[1] + curve.End[1]) / 2;
            const float fraction = (middle - round->Bounds[1]) / (round->Bounds[3] - round->Bounds[1]);
            const auto band = std::min(static_cast<uint32_t>(fraction * libe::GlyphOutline::kBandCount),
                libe::GlyphOutline::kBandCount - 1);
            Require(std::ranges::find(round->Bands[band], index) != round->Bands[band].end());
        }
        Require(face.GetOutline(U' ')->Curves.empty());

        const auto hinted = face.GetHintedOutline(U'A', 16);
        Require(hinted == face.GetHintedOutline(U'A', 16));
        Require(hinted != outline && hinted->PixelHeight == 16 && outline->PixelHeight == 0);
        Require(hinted != face.GetHintedOutline(U'A', 24));
        Require(hinted == face.GetHintedOutline(U'A', 16));
        const auto hintedBitmap = face.Rasterize(U'A', 16);
        Require(hinted->AdvanceX > 0 && hintedBitmap.AdvanceX > 0);
        Require(hinted->Bounds != outline->Bounds);
        Require(hinted->Bounds[3] >= hinted->Bounds[1]);
        Require(face.GetOutline(U'A') == outline);
        Require(face.GetHintedOutline(U' ', 16)->Curves.empty());

        // Exercise cubic/CFF conversion independently of the TrueType diagnostic font.
        FT_Vector points[4]
        {
            {
                0, 0,
            },
            {
                0, 1000,
            },
            {
                1000, 1000,
            },
            {
                1000, 0,
            },
        };
        unsigned char tags[4]
        {
            FT_CURVE_TAG_ON, FT_CURVE_TAG_CUBIC, FT_CURVE_TAG_CUBIC, FT_CURVE_TAG_ON,
        };
        unsigned short contours[1]
        {
            3,
        };
        FT_GlyphSlotRec slot
        {
            .outline =
            {
                .n_contours = 1,
                .n_points = 4,
                .points = points,
                .tags = tags,
                .contours = contours,
            },
        };
        FT_FaceRec synthetic
        {
            .units_per_EM = 1000,
            .glyph = &slot,
        };
        const auto cubic = libe::BuildGlyphOutline(&synthetic, 1);
        Require(cubic->Curves.size() > 2);
        double area = 0;
        for (const auto& curve : cubic->Curves)
        {
            const auto integrand = [&](double t)
            {
                const double x = (1 - t) * (1 - t) * curve.Start[0]
                    + 2 * t * (1 - t) * curve.Control[0] + t * t * curve.End[0];
                const double dy = 2 * ((1 - t) * (curve.Control[1] - curve.Start[1])
                    + t * (curve.End[1] - curve.Control[1]));
                return x * dy;
            };
            area += (integrand(0) + 4 * integrand(0.5) + integrand(1)) / 6;
        }
        Require(std::abs(area - 0.6) < 0.0001);

        const auto glyph = face.Rasterize(U'A', 64);
        Require(glyph.GlyphIndex != 0 && glyph.Width > 0 && glyph.Height > 0);
        Require(glyph.Coverage.size() == static_cast<size_t>(glyph.Width) * glyph.Height);
        Require(glyph.BearingY > 0 && glyph.AdvanceX > 0);
        Require(std::ranges::any_of(glyph.Coverage, [](std::byte value)
        {
            return value == std::byte(255);
        }));
        Require(std::ranges::any_of(glyph.Coverage, [](std::byte value)
        {
            return value > std::byte(0) && value < std::byte(255);
        }));
        const auto small = face.Rasterize(U'A', 16);
        Require(small.Width < glyph.Width && small.Height < glyph.Height);
        Require(face.Rasterize(U'A', 64).Coverage == glyph.Coverage);
        Require(face.GetOutline(U'A') == outline);
        const auto space = face.Rasterize(U' ', 64);
        Require(space.Coverage.empty() && space.AdvanceX > 0);

        face.ClearOutlineCache();
        Require(face.GetOutline(U'A') != outline);
        Require(!outline->Curves.empty());
        Require(face.GetHintedOutline(U'A', 16) != hinted);
        Require(!hinted->Curves.empty());
        std::shared_ptr<const libe::GlyphOutline> retained;
        {
            libe::FontFace temporary(bytes);
            retained = temporary.GetOutline(U'O');
        }
        Require(retained->Curves.size() == round->Curves.size());

        const std::filesystem::path path(u"font test \uD55C\uAE00.ttf");
        {
            std::ofstream file(path, std::ios::binary);
            file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            Require(static_cast<bool>(file));
        }
        libe::FontFace fromFile(path);
        Require(fromFile.Rasterize(U'A', 64).Coverage == glyph.Coverage);
        RequireFailure([&]
        {
            libe::FontFace missing(std::filesystem::path("absent-font.ttf"));
        });
        RequireFailure([&]
        {
            libe::FontFace invalid(transient);
        });
        RequireFailure([&]
        {
            libe::FontFace invalid
            {
                std::span<const std::byte>(),
            };
        });
        for (const auto codePoint : { char32_t(0xd800), char32_t(0x110000), char32_t(0x10ffff) })
        {
            RequireFailure([&]
            {
                face.Rasterize(codePoint, 64);
            });
        }
        for (const auto codePoint : { char32_t(0xd800), char32_t(0x110000), char32_t(0x10ffff) })
        {
            RequireFailure([&]
            {
                face.GetOutline(codePoint);
            });
        }
        for (const auto size :
        {
            0u, 4097u,
        })
        {
            RequireFailure([&]
            {
                face.Rasterize(U'A', size);
            });
        }
        for (const auto size :
        {
            0u, 4097u,
        })
        {
            RequireFailure([&]
            {
                face.GetHintedOutline(U'A', size);
            });
        }
        RequireFailure([&]
        {
            face.GetHintedOutline(char32_t(0xd800), 16);
        });
        RequireFailure([&]
        {
            face.GetHintedOutline(char32_t(0x10ffff), 16);
        });
        std::cout << "Font face checks passed.\n";
        return 0;
    }
    catch (const std::exception& exception)
    {
        std::cerr << exception.what() << '\n';
        return 1;
    }
}
