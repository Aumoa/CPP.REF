#pragma once

#include <filesystem>
#include <vector>

namespace libe
{
    class ProjectBrowser final
    {
    public:
        struct Entry
        {
            std::filesystem::path Path;
            bool IsDirectory;
        };

        explicit ProjectBrowser(const std::filesystem::path& projectRoot);
        void Refresh();
        void OpenParent();
        void Activate(const Entry& entry);

        const std::filesystem::path& GetRoot() const noexcept;
        const std::filesystem::path& GetDirectory() const noexcept;
        const std::filesystem::path& GetSelectedFile() const noexcept;
        const std::vector<Entry>& GetEntries() const noexcept;
        bool HasReadError() const noexcept;

    private:
        std::filesystem::path m_root;
        std::filesystem::path m_directory;
        std::filesystem::path m_selection;
        std::vector<Entry> m_entries;
        bool m_readError = false;
    };
}
