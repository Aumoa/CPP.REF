#pragma once

#include "NativeGameApi.h"
#include "LeafWidget.h"
#include "TextBlock.h"
#include "TextBox.generated.h"

namespace libe
{
    // Single-line append/backspace editor. The caller routes focus and platform input.
    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class SLATE_API TextBox final : public LeafWidget
    {
        GENERATED_BODY()

    public:
        TextBox(std::shared_ptr<FontFace> font, String placeholder, std::size_t maxUnits,
            std::span<const std::shared_ptr<FontFace>> fallbackFonts = {});
        bool Insert(char32_t scalar);
        bool Backspace() noexcept;
        bool Clear() noexcept;
        bool SetComposition(std::u16string_view composition);
        void ClearComposition() noexcept;
        std::u16string_view GetText() const noexcept;
        const TextBlock& GetLabel() const;
        virtual void Paint(SlatePaintContext& context) const override;

    private:
        std::shared_ptr<FontFace> m_font;
        std::vector<std::shared_ptr<FontFace>> m_fallbackFonts;
        String m_placeholder;
        std::u16string m_text;
        std::u16string m_composition;
        std::size_t m_maxUnits;
        SharedRef<TextBlock> m_label;
    };
    LIBE_END_HOST_API
}
