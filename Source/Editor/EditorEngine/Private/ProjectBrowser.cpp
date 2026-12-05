#include "ProjectBrowser.h"
#include "KeyboardState.h"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>

namespace libe
{
    namespace
    {
        char16_t FoldAscii(char16_t value) noexcept
        {
            return value >= u'A' && value <= u'Z' ? static_cast<char16_t>(value + (u'a' - u'A')) : value;
        }

        bool Matches(std::u16string_view name, std::u16string_view query) noexcept
        {
            return query.empty() || std::ranges::search(name, query, {}, FoldAscii, FoldAscii).begin() != name.end();
        }
    }

    ProjectBrowser::ProjectBrowser(const std::filesystem::path& projectRoot, std::filesystem::path builtInRoot)
        : m_root(projectRoot.empty() ? std::filesystem::path() : projectRoot / "Assets")
        , m_builtInRoot(std::move(builtInRoot))
        , m_directory(m_root)
        , m_expanded
        {
            m_root,
        }
    {
    }

    void ProjectBrowser::Prepare(const std::shared_ptr<FontFace>& font,
        std::span<const std::shared_ptr<FontFace>> fallbackFonts)
    {
        m_font = font;
        m_fallbackFonts.assign(fallbackFonts.begin(), fallbackFonts.end());
        m_tree = MakeShared<ListView>(font, fallbackFonts);
        m_contents = MakeShared<ListView>(font, fallbackFonts);
        m_filter = MakeShared<TextBox>(font, String(u"Filter names"), 256, fallbackFonts);
        constexpr std::array<float, 4> kLabelColor
        {
            0.78f, 0.82f, 0.88f, 1.0f,
        };
        m_upLabel = MakeShared<TextBlock>(String(u"Up"), font, 15.0f, kLabelColor);
        m_refreshLabel = MakeShared<TextBlock>(String(u"Refresh"), font, 15.0f, kLabelColor);
        m_pathLabel = MakeShared<TextBlock>(String(), font, 15.0f, kLabelColor, fallbackFonts);
        m_statusLabel = MakeShared<TextBlock>(String(), font, 15.0f, kLabelColor);
        m_sceneStatusLabel = MakeShared<TextBlock>(String(), font, 14.0f, kLabelColor, fallbackFonts);
        constexpr std::array names
        {
            u"New", u"Open", u"Save", u"Save As",
        };
        for (std::size_t command = 0; command < names.size(); ++command)
        {
            m_sceneCommandLabels[command] = MakeShared<TextBlock>(String(names[command]), font, 15.0f, kLabelColor);
        }
        Refresh();
    }

    void ProjectBrowser::Refresh()
    {
        m_paintChanged = true;
        if (m_root.empty())
        {
            m_statusLabel->SetText(String(u"Open a game project to browse assets"));
            return;
        }

        std::error_code error;
        m_canonicalRoot = std::filesystem::canonical(m_root, error);
        m_canonicalBuiltInRoot = std::filesystem::canonical(m_builtInRoot, error);
        while (m_directory != m_root && !IsBrowsableDirectory(m_directory))
        {
            m_directory = m_directory == m_builtInRoot ? m_root : m_directory.parent_path();
        }
        m_readError = false;
        m_entries = ReadDirectory(m_directory, false, m_readError);
        if (m_directory == m_root && IsBrowsableDirectory(m_builtInRoot))
        {
            m_entries.push_back(Entry
            {
                .Path = m_builtInRoot,
                .IsDirectory = true,
            });
        }
        if (std::ranges::find(m_entries, m_selection, &Entry::Path) == m_entries.end())
        {
            m_selection.clear();
        }

        RebuildTree();
        RebuildContents();
    }

    bool ProjectBrowser::IsBuiltInDirectory(const std::filesystem::path& path) const
    {
        const auto relative = path.lexically_relative(m_builtInRoot);
        return !m_builtInRoot.empty() && !relative.empty() && *relative.begin() != "..";
    }

    bool ProjectBrowser::IsBrowsableDirectory(const std::filesystem::path& path) const
    {
        const bool builtIn = IsBuiltInDirectory(path);
        const auto& root = builtIn ? m_builtInRoot : m_root;
        const auto& canonicalRoot = builtIn ? m_canonicalBuiltInRoot : m_canonicalRoot;
        if (canonicalRoot.empty())
        {
            return false;
        }

        std::error_code error;
        const auto resolved = std::filesystem::canonical(path, error);
        const auto relative = path.lexically_relative(root);
        // Compare the resolved destination to the expected path to exclude junctions and symlinks.
        return !error && !relative.empty() && *relative.begin() != ".." &&
            (path == root ? resolved == canonicalRoot : resolved == canonicalRoot / relative) &&
            std::filesystem::is_directory(resolved, error);
    }

    std::vector<ProjectBrowser::Entry> ProjectBrowser::ReadDirectory(
        const std::filesystem::path& path, bool directoriesOnly, bool& failed) const
    {
        std::vector<Entry> entries;
        if (!IsBrowsableDirectory(path))
        {
            failed = true;
            return entries;
        }

        std::error_code error;
        std::filesystem::directory_iterator cursor(path, error);
        const std::filesystem::directory_iterator end;
        while (!error && cursor != end)
        {
            std::error_code entryError;
            const auto status = cursor->symlink_status(entryError);
            const auto& child = cursor->path();
            const bool folder = std::filesystem::is_directory(status);
            const bool metadata = child.extension() == ".meta" && child.stem().extension() == ".libeasset";
            if (!entryError && ((folder && IsBrowsableDirectory(child)) ||
                (!directoriesOnly && std::filesystem::is_regular_file(status) && !metadata)))
            {
                entries.push_back(Entry
                {
                    child, folder,
                });
            }
            cursor.increment(error);
        }

        failed = static_cast<bool>(error);
        std::ranges::sort(entries, [](const Entry& a, const Entry& b)
        {
            return a.IsDirectory != b.IsDirectory ? a.IsDirectory : a.Path < b.Path;
        });
        return entries;
    }

    void ProjectBrowser::Open(const std::filesystem::path& folder, const std::filesystem::path& selectedFile)
    {
        if ((folder != m_root && !IsBrowsableDirectory(folder)) || (folder == m_directory && selectedFile.empty()))
        {
            return;
        }

        if (folder != m_directory)
        {
            m_directory = folder;
            const auto& root = IsBuiltInDirectory(folder) ? m_builtInRoot : m_root;
            for (auto parent = folder; parent != root; parent = parent.parent_path())
            {
                m_expanded.insert(parent);
            }
            m_expanded.insert(root);
            m_contents->ScrollToStart();
        }
        m_selection = selectedFile;
        Refresh();
    }

    void ProjectBrowser::RevealFile(const std::filesystem::path& path)
    {
        m_paintChanged = true;
        std::error_code error;
        const auto parent = std::filesystem::canonical(path.parent_path(), error);
        if (error)
        {
            return;
        }

        auto relative = parent.lexically_relative(m_canonicalRoot);
        const auto* root = &m_root;
        if (relative.empty() || *relative.begin() == "..")
        {
            relative = parent.lexically_relative(m_canonicalBuiltInRoot);
            root = &m_builtInRoot;
        }
        if (relative.empty() || *relative.begin() == "..")
        {
            return;
        }

        const auto folder = relative == "." ? *root : *root / relative;
        if (!Matches(path.filename().u16string(), m_filter->GetText()))
        {
            m_filter->Clear();
        }
        Open(folder, folder / path.filename());
        if (const auto row = m_tree->GetSelectedRow())
        {
            m_tree->RevealRow(*row);
        }
        if (const auto row = m_contents->GetSelectedRow())
        {
            m_contents->RevealRow(*row);
        }
    }

    void ProjectBrowser::RebuildTree()
    {
        m_folders.clear();
        std::vector<ListView::Row> rows;
        std::optional<std::size_t> selected;
        AppendFolders(m_root, 0, rows, selected);
        if (IsBrowsableDirectory(m_builtInRoot))
        {
            AppendFolders(m_builtInRoot, 0, rows, selected);
        }
        m_tree->SetRows(std::move(rows));
        m_tree->SetSelectedRow(selected);
    }

    void ProjectBrowser::AppendFolders(const std::filesystem::path& directory, std::size_t depth,
        std::vector<ListView::Row>& rows, std::optional<std::size_t>& selected)
    {
        // Keep folder labels visible as indentation grows in a narrow pane.
        const float inset = 6.0f + static_cast<float>(std::min<std::size_t>(depth, 4)) * 9.0f;
        const bool expanded = m_expanded.contains(directory);
        if (directory == m_directory)
        {
            selected = rows.size();
        }
        const auto filename = directory == m_builtInRoot ? u"Engine Assets" : directory.filename().u16string();
        m_folders.push_back(FolderRow
        {
            directory, inset,
        });
        rows.push_back(ListView::Row
        {
            .Text = Display(String((expanded ? u"-  " : u"+  ") + filename)),
            .TextInset = inset,
        });

        if (expanded)
        {
            bool failed = false;
            for (const auto& entry : ReadDirectory(directory, true, failed))
            {
                AppendFolders(entry.Path, depth + 1, rows, selected);
            }
        }
    }

    void ProjectBrowser::RebuildContents()
    {
        m_visibleEntries.clear();
        std::vector<ListView::Row> rows;
        std::optional<std::size_t> selected;
        const auto query = m_filter->GetText();
        for (std::size_t index = 0; index < m_entries.size(); ++index)
        {
            const auto& entry = m_entries[index];
            auto name = entry.Path == m_builtInRoot ? u"Engine Assets" : entry.Path.filename().u16string();
            if (!Matches(name, query))
            {
                continue;
            }

            if (entry.Path == m_selection)
            {
                selected = rows.size();
            }
            m_visibleEntries.push_back(index);
            if (entry.IsDirectory)
            {
                name = u"> " + name;
            }
            rows.push_back(ListView::Row
            {
                .Text = Display(String(name)),
            });
        }

        m_contents->SetRows(std::move(rows));
        m_contents->SetSelectedRow(selected);
        auto displayPath = m_directory.lexically_relative(m_root.parent_path());
        if (IsBuiltInDirectory(m_directory))
        {
            displayPath = "Engine Assets";
            if (m_directory != m_builtInRoot)
            {
                displayPath /= m_directory.lexically_relative(m_builtInRoot);
            }
        }
        m_pathLabel->SetText(Display(String(displayPath.generic_u16string())));
        if (m_readError)
        {
            m_statusLabel->SetText(String(u"Folder unavailable"));
        }
        else
        {
            m_statusLabel->SetText(String(query.empty() ? u"Folder is empty" : u"No matching items"));
        }
    }

    bool ProjectBrowser::ContainsRect(const SlateRect& rect, float x, float y) const noexcept
    {
        const auto point = m_geometry.RootToLocal(SlatePoint
        {
            x, y,
        });
        return m_geometry.Contains(SlatePoint
        {
            x, y,
        }) && rect.Contains(point.X + m_bounds.X, point.Y + m_bounds.Y);
    }

    void ProjectBrowser::Arrange(const SlateRect& bounds, const SlateGeometry& geometry) noexcept
    {
        m_geometry = geometry;
        m_bounds = bounds;
        const float x = bounds.X + 6;
        const float y = bounds.Y + 6;
        const float width = std::max(0.0f, bounds.Width - 12);
        const float height = std::max(0.0f, bounds.Height - 101);
        const float treeWidth = width >= 230 ? std::clamp(width * 0.4f, 90.0f, 240.0f) : 0;
        const float divider = treeWidth > 0 ? 4.0f : 0;
        const float refreshWidth = std::clamp(width - 35, 0.0f, 57.0f);
        m_layout = Layout
        {
            .Up =
            {
                x, y, std::min(29.0f, width), 22,
            },
            .Refresh =
            {
                x + std::min(35.0f, width), y, refreshWidth, 22,
            },
            .Search =
            {
                x + std::min(98.0f, width), y, std::max(0.0f, width - 98), 22,
            },
            .Path =
            {
                x, y + 25, width, 20,
            },
            .SceneCommands = {},
            .Tree =
            {
                x, y + 69, treeWidth, height,
            },
            .Contents =
            {
                x + treeWidth + divider, y + 69, width - treeWidth - divider, height,
            },
            .SceneStatus =
            {
                x, y + 71 + height, width, 20,
            },
        };
        const float commandWidth = width / m_layout.SceneCommands.size();
        for (std::size_t command = 0; command < m_layout.SceneCommands.size(); ++command)
        {
            m_layout.SceneCommands[command] = SlateRect
            {
                x + commandWidth * command, y + 45, std::max(0.0f, commandWidth - 3.0f), 21,
            };
        }
        m_tree->ArrangeGeometry(geometry.MakeChild(SlateRect
        {
            m_layout.Tree.X - bounds.X, m_layout.Tree.Y - bounds.Y,
            m_layout.Tree.Width, m_layout.Tree.Height,
        }), SlatePoint
        {
            m_layout.Tree.X, m_layout.Tree.Y,
        });
        m_contents->ArrangeGeometry(geometry.MakeChild(SlateRect
        {
            m_layout.Contents.X - bounds.X, m_layout.Contents.Y - bounds.Y,
            m_layout.Contents.Width, m_layout.Contents.Height,
        }), SlatePoint
        {
            m_layout.Contents.X, m_layout.Contents.Y,
        });
        m_filter->ArrangeGeometry(geometry.MakeChild(SlateRect
        {
            m_layout.Search.X - bounds.X, m_layout.Search.Y - bounds.Y,
            m_layout.Search.Width, m_layout.Search.Height,
        }), SlatePoint
        {
            m_layout.Search.X, m_layout.Search.Y,
        });
    }

    ProjectBrowser::ClickResult ProjectBrowser::Click(float x, float y)
    {
        m_paintChanged = true;
        m_filterFocused = !m_root.empty() && ContainsRect(m_layout.Search, x, y);
        if (m_root.empty() || m_filterFocused)
        {
            return ClickResult::Handled;
        }

        constexpr std::array commands
        {
            ClickResult::NewScene, ClickResult::OpenScene, ClickResult::SaveScene, ClickResult::SaveSceneAs,
        };
        for (std::size_t command = 0; command < commands.size(); ++command)
        {
            if (ContainsRect(m_layout.SceneCommands[command], x, y))
            {
                return commands[command];
            }
        }
        if (ContainsRect(m_layout.Up, x, y) && CanGoUp())
        {
            Open(m_directory == m_builtInRoot ? m_root : m_directory.parent_path());
        }
        else if (ContainsRect(m_layout.Refresh, x, y))
        {
            Refresh();
            return ClickResult::Refresh;
        }
        else if (const auto folderRow = m_tree->HitTest(x, y))
        {
            const auto folder = m_folders[*folderRow];
            const auto point = m_tree->RootToLayout(SlatePoint
            {
                x, y,
            });
            if (point.X >= m_layout.Tree.X + folder.ExpanderInset - 3 &&
                point.X < m_layout.Tree.X + folder.ExpanderInset + 13)
            {
                if (!m_expanded.erase(folder.Path))
                {
                    m_expanded.insert(folder.Path);
                }
                RebuildTree();
            }
            else
            {
                Open(folder.Path);
            }
        }
        else if (const auto row = m_contents->HitTest(x, y))
        {
            const auto& entry = m_entries[m_visibleEntries[*row]];
            if (entry.IsDirectory)
            {
                Open(entry.Path);
            }
            else
            {
                m_selection = entry.Path;
                m_contents->SetSelectedRow(row);
                return ClickResult::File;
            }
        }
        return ClickResult::Handled;
    }

    bool ProjectBrowser::Scroll(float x, float y, float vertical) noexcept
    {
        const bool changed = ContainsRect(m_layout.Tree, x, y) ?
            m_tree->Scroll(vertical) : ContainsRect(m_layout.Contents, x, y) && m_contents->Scroll(vertical);
        m_paintChanged |= changed;
        return changed;
    }

    bool ProjectBrowser::ConsumePaintChange() noexcept
    {
        return std::exchange(m_paintChanged, false);
    }

    bool ProjectBrowser::HandleKey(Key key)
    {
        m_paintChanged = true;
        if (key == Key::Enter)
        {
            return Blur();
        }
        if (key == Key::Backspace ? m_filter->Backspace() : key == Key::Escape && m_filter->Clear())
        {
            m_contents->ScrollToStart();
            RebuildContents();
            return true;
        }
        return key == Key::Escape && Blur();
    }

    bool ProjectBrowser::HandleText(char32_t scalar)
    {
        m_paintChanged = true;
        if (!m_filter->Insert(scalar))
        {
            return false;
        }

        m_contents->ScrollToStart();
        RebuildContents();
        return true;
    }

    bool ProjectBrowser::Blur() noexcept
    {
        if (m_filterFocused)
        {
            m_paintChanged = true;
            m_filter->ClearComposition();
        }
        return std::exchange(m_filterFocused, false);
    }

    bool ProjectBrowser::SetComposition(std::u16string_view composition)
    {
        const bool changed = m_filter->SetComposition(composition);
        m_paintChanged |= changed;
        return changed;
    }

    std::filesystem::path ProjectBrowser::GetSceneSaveDirectory()
    {
        const auto& directory = IsBuiltInDirectory(m_directory) ? m_root : m_directory;
        if (!m_root.empty() && directory == m_root && !std::filesystem::exists(m_root))
        {
            std::filesystem::create_directory(m_root);
        }
        if (m_canonicalRoot.empty())
        {
            Refresh();
        }
        if (!IsBrowsableDirectory(directory))
        {
            throw std::runtime_error("Browse to a writable project Assets folder.");
        }
        return directory;
    }

    void ProjectBrowser::SetSceneStatus(const String& status)
    {
        const auto text = Display(status);
        if (m_sceneStatusLabel->GetText() != text)
        {
            m_paintChanged = true;
            m_sceneStatusLabel->SetText(text);
        }
    }

    String ProjectBrowser::Display(String text) const
    {
        return TextBlock::ReplaceUnsupportedGlyphs(text, *m_font, m_fallbackFonts);
    }

    const std::filesystem::path& ProjectBrowser::GetRoot() const noexcept
    {
        return m_root;
    }

    const std::filesystem::path& ProjectBrowser::GetSelectedFile() const noexcept
    {
        return m_selection;
    }

    const ProjectBrowser::Layout& ProjectBrowser::GetLayout() const noexcept
    {
        return m_layout;
    }

    bool ProjectBrowser::CanGoUp() const noexcept
    {
        return m_directory != m_root;
    }

    bool ProjectBrowser::HasTextFocus() const noexcept
    {
        return m_filterFocused;
    }

    ListView& ProjectBrowser::GetTree() noexcept
    {
        return *m_tree;
    }

    ListView& ProjectBrowser::GetContents() noexcept
    {
        return *m_contents;
    }

    const TextBlock& ProjectBrowser::GetUpLabel() const noexcept
    {
        return *m_upLabel;
    }

    const TextBlock& ProjectBrowser::GetRefreshLabel() const noexcept
    {
        return *m_refreshLabel;
    }

    const TextBlock& ProjectBrowser::GetInputLabel()
    {
        return m_filter->GetLabel();
    }

    const TextBlock& ProjectBrowser::GetPathLabel() const noexcept
    {
        return *m_pathLabel;
    }

    const TextBlock& ProjectBrowser::GetStatusLabel() const noexcept
    {
        return *m_statusLabel;
    }

    const TextBlock& ProjectBrowser::GetSceneCommandLabel(std::size_t command) const noexcept
    {
        return *m_sceneCommandLabels[command];
    }

    const TextBlock& ProjectBrowser::GetSceneStatusLabel() const noexcept
    {
        return *m_sceneStatusLabel;
    }
}
