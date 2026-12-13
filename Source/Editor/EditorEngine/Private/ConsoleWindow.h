#pragma once

#include "EditorWindow.h"
#include "Internal/LogHistory.h"
#include "ConsoleWindow.generated.h"

namespace libe
{
    LIBECLASS()
    class ConsoleWindow final : public EditorWindow
    {
        GENERATED_BODY()

    public:
        ConsoleWindow(std::shared_ptr<FontFace> font, std::span<const std::shared_ptr<FontFace>> fallback);
        void Refresh();
        void Click(float x, float y);
        virtual bool OnPointerWheel(float x, float y, float horizontal, float vertical, bool isPrecise) override;
        virtual void PaintContent(SlatePaintContext& context) const override;

    private:
        struct Row
        {
            std::size_t Index;
            std::size_t Count;
        };

        void Rebuild();
        std::size_t Capacity() const;
        std::size_t DetailCapacity() const;
        std::size_t FirstRow() const;
        float DetailTop() const;
        void WrapDetail(float width) const;

        std::shared_ptr<FontFace> m_font;
        std::vector<std::shared_ptr<FontFace>> m_fallback;
        SharedRef<TextBlock> m_label;
        std::vector<detail::LogEntry> m_entries;
        std::vector<Row> m_rows;
        std::array<std::size_t, 3> m_counts{};
        std::array<bool, 3> m_enabled
        {
            true, true, true,
        };
        bool m_collapse = false;
        uint64_t m_seen = 0;
        uint64_t m_cleared = 0;
        uint64_t m_selected = 0;
        std::size_t m_first = 0;
        bool m_follow = true;
        mutable std::vector<String> m_lines;
        mutable std::size_t m_topLine = 0;
        mutable float m_wrapWidth = 0;
    };
}
