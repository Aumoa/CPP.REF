#include "FontFace.h"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace
{
    static constexpr uint8_t kFontBytes[]
    {
#include <AbelRegular.inc>
    };

    void Require(bool condition)
    {
        if (!condition)
        {
            throw std::runtime_error("Font face check failed.");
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

int main()
{
    try
    {
        const auto bytes = std::as_bytes(std::span(kFontBytes));
        std::vector<std::byte> transient(bytes.begin(), bytes.end());
        libe::FontFace face(transient);
        std::ranges::fill(transient, std::byte(0));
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
        const auto space = face.Rasterize(U' ', 64);
        Require(space.Coverage.empty() && space.AdvanceX > 0);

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
        for (const auto size : { 0u, 4097u })
        {
            RequireFailure([&]
            {
                face.Rasterize(U'A', size);
            });
        }
        std::cout << "Font face checks passed.\n";
        return 0;
    }
    catch (const std::exception& exception)
    {
        std::cerr << exception.what() << '\n';
        return 1;
    }
}
