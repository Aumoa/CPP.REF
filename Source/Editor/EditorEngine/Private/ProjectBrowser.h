#pragma once

#include "ListView.h"
#include "TextBox.h"
#include <filesystem>
#include <set>

namespace libe
{
    enum class Key;

    class ProjectBrowser final
    {
    public:
        struct Layout
        {
            SlateRect Up;
            SlateRect Refresh;
            SlateRect Search;
            SlateRect Path;
            SlateRect Tree;
            SlateRect Contents;
        };

        enum class ClickResult
        {
            Handled,
            Refresh,
            File,
        };

        explicit ProjectBrowser(const std::filesystem::path& projectRoot);
        void Prepare(const std::shared_ptr<FontFace>& font,
            std::span<const std::shared_ptr<FontFace>> fallbackFonts);
        void Refresh();
        void Arrange(const SlateRect& bounds) noexcept;
        ClickResult Click(float x, float y);
        bool Scroll(float x, float y, float vertical) noexcept;
        bool HandleKey(Key key);
        bool HandleText(char32_t scalar);
        bool SetComposition(std::u16string_view composition);
        bool Blur() noexcept;

        const std::filesystem::path& GetRoot() const noexcept;
        const std::filesystem::path& GetSelectedFile() const noexcept;
        const Layout& GetLayout() const noexcept;
        bool CanGoUp() const noexcept;
        bool HasFilterFocus() const noexcept;
        ListView& GetTree() noexcept;
        ListView& GetContents() noexcept;
        const TextBlock& GetUpLabel() const noexcept;
        const TextBlock& GetRefreshLabel() const noexcept;
        const TextBlock& GetFilterLabel();
        const TextBlock& GetPathLabel() const noexcept;
        const TextBlock& GetStatusLabel() const noexcept;

    private:
        struct Entry
        {
            std::filesystem::path Path;
            bool IsDirectory;
        };

        struct FolderRow
        {
            std::filesystem::path Path;
            float ExpanderInset;
        };

        bool IsBrowsableDirectory(const std::filesystem::path& path) const;
        std::vector<Entry> ReadDirectory(const std::filesystem::path& path, bool directoriesOnly, bool& failed) const;
        void Open(const std::filesystem::path& folder);
        void RebuildTree();
        void AppendFolders(const std::filesystem::path& directory, std::size_t depth,
            std::vector<ListView::Row>& rows, std::optional<std::size_t>& selected);
        void RebuildContents();
        String Display(String text) const;

        std::filesystem::path m_root;
        std::filesystem::path m_canonicalRoot;
        std::filesystem::path m_directory;
        std::filesystem::path m_selection;
        std::set<std::filesystem::path> m_expanded;
        std::vector<Entry> m_entries;
        std::vector<FolderRow> m_folders;
        std::vector<std::size_t> m_visibleEntries;
        Layout m_layout;
        std::shared_ptr<FontFace> m_font;
        std::vector<std::shared_ptr<FontFace>> m_fallbackFonts;
        SharedPtr<ListView> m_tree;
        SharedPtr<ListView> m_contents;
        SharedPtr<TextBox> m_filter;
        SharedPtr<TextBlock> m_upLabel;
        SharedPtr<TextBlock> m_refreshLabel;
        SharedPtr<TextBlock> m_pathLabel;
        SharedPtr<TextBlock> m_statusLabel;
        bool m_filterFocused = false;
        bool m_readError = false;
    };
}
