#pragma once

#include "ListView.h"
#include "TextBox.h"
#include <array>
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
            std::array<SlateRect, 4> SceneCommands;
            SlateRect Tree;
            SlateRect Contents;
            SlateRect SceneStatus;
        };

        enum class ClickResult
        {
            Handled,
            Refresh,
            File,
            NewScene,
            OpenScene,
            SaveScene,
            SaveSceneAs,
        };

        ProjectBrowser(const std::filesystem::path& projectRoot, std::filesystem::path builtInRoot);
        void Prepare(const std::shared_ptr<FontFace>& font,
            std::span<const std::shared_ptr<FontFace>> fallbackFonts);
        void Refresh();
        bool ConsumePaintChange() noexcept;
        void RevealFile(const std::filesystem::path& path);
        void Arrange(const SlateRect& bounds, const SlateGeometry& geometry) noexcept;
        ClickResult Click(float x, float y);
        bool Scroll(float x, float y, float vertical) noexcept;
        bool HandleKey(Key key);
        bool HandleText(char32_t scalar);
        bool SetComposition(std::u16string_view composition);
        bool Blur() noexcept;
        std::filesystem::path GetSceneSaveDirectory();
        void SetSceneStatus(const String& status);

        const std::filesystem::path& GetRoot() const noexcept;
        const std::filesystem::path& GetSelectedFile() const noexcept;
        const Layout& GetLayout() const noexcept;
        bool CanGoUp() const noexcept;
        bool HasTextFocus() const noexcept;
        ListView& GetTree() noexcept;
        ListView& GetContents() noexcept;
        const TextBlock& GetUpLabel() const noexcept;
        const TextBlock& GetRefreshLabel() const noexcept;
        const TextBlock& GetInputLabel();
        const TextBlock& GetPathLabel() const noexcept;
        const TextBlock& GetStatusLabel() const noexcept;
        const TextBlock& GetSceneCommandLabel(std::size_t command) const noexcept;
        const TextBlock& GetSceneStatusLabel() const noexcept;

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
        bool IsBuiltInDirectory(const std::filesystem::path& path) const;
        std::vector<Entry> ReadDirectory(const std::filesystem::path& path, bool directoriesOnly, bool& failed) const;
        void Open(const std::filesystem::path& folder, const std::filesystem::path& selectedFile = {});
        void RebuildTree();
        void AppendFolders(const std::filesystem::path& directory, std::size_t depth,
            std::vector<ListView::Row>& rows, std::optional<std::size_t>& selected);
        void RebuildContents();
        String Display(String text) const;

        std::filesystem::path m_root;
        std::filesystem::path m_canonicalRoot;
        std::filesystem::path m_builtInRoot;
        std::filesystem::path m_canonicalBuiltInRoot;
        std::filesystem::path m_directory;
        std::filesystem::path m_selection;
        std::set<std::filesystem::path> m_expanded;
        std::vector<Entry> m_entries;
        std::vector<FolderRow> m_folders;
        std::vector<std::size_t> m_visibleEntries;
        bool ContainsRect(const SlateRect& rect, float x, float y) const noexcept;
        SlateGeometry m_geometry;
        SlateRect m_bounds;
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
        std::array<SharedPtr<TextBlock>, 4> m_sceneCommandLabels;
        SharedPtr<TextBlock> m_sceneStatusLabel;
        bool m_paintChanged = true;
        bool m_filterFocused = false;
        bool m_readError = false;
    };
}
