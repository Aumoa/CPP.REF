#pragma once

#include "NativeGameApi.h"
#include "LeafWidget.h"
#include "String_.h"
#include "ScriptText.h"
#include "SlateDrawData.h"
#include <vector>
#include <unordered_map>
#include <span>
#include "TextBlock.generated.h"

namespace libe
{
    class FontFace;

    // UI-thread-confined simple left-to-right text with cached layout and paint data.
    // Retains the face for subsequent edits. Optional ordered fallback faces. No shaping or wrapping yet.
#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#pragma warning(push)
#pragma warning(disable: 4251 4275)
#endif
    LIBECLASS()
    class LIBE_GAME_API TextBlock final : public LeafWidget
    {
        GENERATED_BODY()

    public:
        TextBlock();
        LIBEFUNCTION(Property, Name=Text)
        String GetScriptText() const;
        LIBEFUNCTION(Property, Name=Text)
        void SetTextValue(const ScriptText& text);
        TextBlock(String text, std::shared_ptr<FontFace> font, float pixelHeight, const std::array<float, 4>& color,
            std::span<const std::shared_ptr<FontFace>> fallbackFonts = {});
        void SetText(String text);
        const String& GetText() const noexcept;
        static String ReplaceUnsupportedGlyphs(const String& text, const FontFace& font,
            std::span<const std::shared_ptr<FontFace>> fallbackFonts = {});
        // Logical advance width (including spaces) and line-box height; ink may overhang.
        std::array<float, 2> GetSize() const noexcept;
        // Origin is the top-left line box. Negative ink/origins are clipped at target zero.
        // Borrowed until a different-origin Paint, successful SetText, or destruction.
        virtual void Paint(SlatePaintContext& context) const override;
        void Paint(SlatePaintContext& context, const SlateGeometry& geometry) const;
        std::span<const SlateColorRect> Paint(int32_t x, int32_t y) const;

        virtual void AppendDraws(std::vector<SlateColorRect>& draws) const override;

    protected:
        virtual SlateSize MeasureContent() noexcept override;

    private:
        struct PositionedGlyph
        {
            std::shared_ptr<const GlyphOutline> Outline;
            double X;
            double Baseline;
        };

        struct ResolvedGlyph
        {
            std::shared_ptr<const GlyphOutline> Outline;
            FontFace* Face;
        };

        const ResolvedGlyph& GetGlyph(char32_t scalar);

        double GetKerning(uint32_t left, uint32_t right);

        std::shared_ptr<FontFace> m_font;
        double m_lineHeight;
        double m_ascender;
        std::vector<std::shared_ptr<FontFace>> m_fallbackFonts;
        std::unordered_map<char32_t, ResolvedGlyph> m_outlines;
        std::unordered_map<uint64_t, double> m_kerning;
        String m_text;
        float m_pixelHeight;
        std::array<float, 4> m_color;
        std::array<float, 2> m_size
        {
        };
        std::vector<PositionedGlyph> m_glyphs;
        std::vector<PositionedGlyph> m_layoutScratch;
        mutable std::vector<SlateColorRect> m_paint;
        mutable int32_t m_paintX = 0;
        mutable int32_t m_paintY = 0;
        mutable bool m_paintValid = false;
    };
#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#pragma warning(pop)
#endif
}
