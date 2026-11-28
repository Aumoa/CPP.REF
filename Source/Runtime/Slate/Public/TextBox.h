#pragma once

#include "TextBlock.h"
#include "TextBox.generated.h"

namespace libe
{
    // Single-line append/backspace editor. The caller routes focus and platform input.
    LIBECLASS()
    class TextBox final : public Widget
    {
        GENERATED_BODY()

    public:
        TextBox(std::shared_ptr<FontFace> font, String placeholder, std::size_t maxUnits);
        bool Insert(char32_t scalar);
        bool Backspace() noexcept;
        bool Clear() noexcept;
        std::u16string_view GetText() const noexcept;
        const TextBlock& GetLabel();

    private:
        std::shared_ptr<FontFace> m_font;
        String m_placeholder;
        std::u16string m_text;
        std::size_t m_maxUnits;
        SharedRef<TextBlock> m_label;
    };
}
