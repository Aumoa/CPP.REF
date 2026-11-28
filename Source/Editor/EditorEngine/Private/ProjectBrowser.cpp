#include "ProjectBrowser.h"

#include <algorithm>
#include <system_error>

namespace libe
{
    ProjectBrowser::ProjectBrowser(const std::filesystem::path& projectRoot)
        : m_root(projectRoot.empty() ? std::filesystem::path() : projectRoot / "Assets")
        , m_directory(m_root)
    {
    }

    void ProjectBrowser::Refresh()
    {
        m_entries.clear();
        m_readError = false;
        if (m_directory.empty())
        {
            return;
        }

        std::error_code error;
        std::filesystem::directory_iterator cursor(m_directory, error);
        const std::filesystem::directory_iterator end;
        while (!error && cursor != end)
        {
            std::error_code entryError;
            const auto status = cursor->symlink_status(entryError);
            const bool isDirectory = std::filesystem::is_directory(status);
            const auto path = cursor->path();
            const bool isAssetMetadata = path.extension() == ".meta" && path.stem().extension() == ".libeasset";
            if (!entryError && (isDirectory || (std::filesystem::is_regular_file(status) && !isAssetMetadata)))
            {
                m_entries.push_back(
                {
                    .Path = path,
                    .IsDirectory = isDirectory,
                });
            }
            cursor.increment(error);
        }
        m_readError = static_cast<bool>(error);
        if (m_readError)
        {
            m_entries.clear();
        }

        std::ranges::sort(m_entries, [](const Entry& a, const Entry& b)
        {
            return a.IsDirectory != b.IsDirectory ? a.IsDirectory : a.Path < b.Path;
        });
        if (std::ranges::find(m_entries, m_selection, &Entry::Path) == m_entries.end())
        {
            m_selection.clear();
        }
    }

    void ProjectBrowser::OpenParent()
    {
        if (m_directory != m_root)
        {
            m_directory = m_directory.parent_path();
            Refresh();
        }
    }

    void ProjectBrowser::Activate(const Entry& entry)
    {
        if (!entry.IsDirectory)
        {
            m_selection = entry.Path;
            return;
        }

        // Check the resolved location as well, since a Windows junction may present as a directory.
        std::error_code error;
        const auto root = std::filesystem::canonical(m_root, error);
        if (error)
        {
            Refresh();
            return;
        }
        const auto directory = std::filesystem::canonical(entry.Path, error);
        const auto relative = directory.lexically_relative(root);
        if (error || relative.empty() || *relative.begin() == "..")
        {
            return;
        }
        m_directory = entry.Path;
        Refresh();
    }

    const std::filesystem::path& ProjectBrowser::GetRoot() const noexcept
    {
        return m_root;
    }

    const std::filesystem::path& ProjectBrowser::GetDirectory() const noexcept
    {
        return m_directory;
    }

    const std::filesystem::path& ProjectBrowser::GetSelectedFile() const noexcept
    {
        return m_selection;
    }

    const std::vector<ProjectBrowser::Entry>& ProjectBrowser::GetEntries() const noexcept
    {
        return m_entries;
    }

    bool ProjectBrowser::HasReadError() const noexcept
    {
        return m_readError;
    }
}
