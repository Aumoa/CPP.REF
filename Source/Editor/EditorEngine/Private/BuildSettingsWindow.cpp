#include "BuildSettingsWindow.h"

#include "AssetMetadata.h"
#include "AssetYaml.h"
#include "PlatformApplication.h"
#include "PlatformProcess.h"
#include "SceneFile.h"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <set>
#include <stdexcept>
#include <utility>

namespace libe
{
    bool EditorBuildService::StartRefresh()
    {
        return false;
    }

    bool EditorBuildService::StartPackage(const EditorText&, PackagePlatform, bool)
    {
        return false;
    }

    PackageBuildState EditorBuildService::GetBuildState()
    {
        return PackageBuildState::Idle;
    }

    PackageBuildStage EditorBuildService::GetBuildStage()
    {
        return PackageBuildStage::StartBuildTool;
    }

    void EditorBuildService::CancelPackage()
    {
    }

    void EditorBuildService::SetPackageTarget(const EditorText& target)
    {
        m_packageTarget = target.Value;
    }

    const String& EditorBuildService::GetPackageTarget() const noexcept
    {
        return m_packageTarget;
    }

    namespace
    {
        namespace fs = std::filesystem;
        constexpr auto kMaxSettingsBytes = 1024 * 1024;

        constexpr auto kMaxEntries = 4096;

        const YamlNode* FindField(const YamlNode& map, std::string_view name)
        {
            if (map.Type == YamlKind::Mapping)
            {
                for (std::size_t index = 0; index < map.Children.size(); index += 2)
                {
                    const auto& key = map.Children[index];
                    if (key.Type == YamlKind::Scalar && key.Text == name)
                    {
                        return &map.Children[index + 1];
                    }
                }
            }
            return nullptr;
        }

        YamlNode ReadSettingsDocument(const fs::path& path)
        {
            std::ifstream file(path, std::ios::binary | std::ios::ate);
            const auto size = static_cast<std::streamoff>(file.tellg());
            if (size < 1 || size > kMaxSettingsBytes)
            {
                throw std::runtime_error("Could not read build settings: " + path.string());
            }

            std::string contents(static_cast<std::size_t>(size), '\0');
            file.seekg(0);
            if (!file.read(contents.data(), size))
            {
                throw std::runtime_error("Could not read build settings: " + path.string());
            }
            return ParseAssetYaml(contents);
        }

        void WriteSettingsDocument(const fs::path& path, std::string_view contents)
        {
            auto temporary = path;
            temporary += "." + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".tmp";
            try
            {
                fs::create_directories(path.parent_path());
                std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
                file.exceptions(std::ios::failbit | std::ios::badbit);
                file << contents;
                file.close();
                fs::rename(temporary, path);
            }
            catch (...)
            {
                std::error_code ignored;
                fs::remove(temporary, ignored);
                throw;
            }
        }
    }

    BuildSettingsWindow::Settings BuildSettingsWindow::LoadSettings() const
    {
        const auto& path = fs::exists(fs::symlink_status(m_settingsPath)) ? m_settingsPath : m_legacySettingsPath;
        if (!fs::exists(fs::symlink_status(path)))
        {
            return {};
        }

        const auto root = ReadSettingsDocument(path);
        const auto* version = FindField(root, "version");
        const auto* scenes = FindField(root, "scenes");
        const auto* profiles = FindField(root, "additionalAssets");
        if (!version || version->Type != YamlKind::Scalar ||
            !((version->Text == "1" && root.Children.size() == 4) ||
                (version->Text == "2" && root.Children.size() == 6 && profiles && profiles->Type == YamlKind::Mapping)) ||
            !scenes || scenes->Type != YamlKind::Sequence || scenes->Children.size() > kMaxEntries)
        {
            throw std::runtime_error("Invalid build settings in " + path.string());
        }

        Settings settings;
        std::set<std::string_view> sceneGuids;
        for (const auto& scene : scenes->Children)
        {
            if (scene.Type != YamlKind::Scalar || !IsAssetGuid(scene.Text) || !sceneGuids.insert(scene.Text).second)
            {
                throw std::runtime_error("Expected unique scene GUIDs in " + path.string());
            }
            settings.Scenes.push_back(AssetEntry
            {
                .Type = std::string(kSceneAssetType),
                .Guid = scene.Text,
            });
        }

        if (profiles)
        {
            for (std::size_t index = 0; index < profiles->Children.size(); index += 2)
            {
                const auto& name = profiles->Children[index];
                const auto& list = profiles->Children[index + 1];
                if (name.Type != YamlKind::Scalar || name.Text.empty() || list.Type != YamlKind::Sequence ||
                    list.Children.size() > kMaxEntries || settings.AdditionalAssets.contains(name.Text))
                {
                    throw std::runtime_error("Invalid additional asset profile in " + path.string());
                }

                auto& entries = settings.AdditionalAssets[name.Text];
                std::set<std::string_view> seen;
                for (const auto& record : list.Children)
                {
                    const auto* asset = FindField(record, "$asset");
                    const auto* type = asset ? FindField(*asset, "type") : nullptr;
                    const auto* guid = asset ? FindField(*asset, "guid") : nullptr;
                    if (!asset || record.Children.size() != 2 || asset->Children.size() != 4 ||
                        !type || type->Type != YamlKind::Scalar || type->Text.empty() || type->Text == kSceneAssetType ||
                        !guid || guid->Type != YamlKind::Scalar || !IsAssetGuid(guid->Text) ||
                        !seen.insert(guid->Text).second)
                    {
                        throw std::runtime_error("Invalid additional asset reference in " + path.string() + " for " + name.Text);
                    }
                    entries.emplace_back(type->Text, guid->Text);
                }
            }
        }
        return settings;
    }

    void BuildSettingsWindow::SaveSettings(const Settings& settings) const
    {
        std::string contents = settings.AdditionalAssets.empty() ? "version: 1\n" : "version: 2\n";
        contents += settings.Scenes.empty() ? "scenes: []\n" : "scenes:\n";
        for (const auto& scene : settings.Scenes)
        {
            contents += "  - " + scene.Guid + '\n';
        }
        if (!settings.AdditionalAssets.empty())
        {
            const auto quote = [](const std::string& value)
            {
                return WriteAssetYaml(YamlNode
                {
                    .Type = YamlKind::Scalar,
                    .Text = value,
                    .Children = {},
                });
            };
            contents += "additionalAssets:\n";
            for (const auto& [name, entries] : settings.AdditionalAssets)
            {
                contents += "  " + quote(name) + (entries.empty() ? ": []\n" : ":\n");
                for (const auto& entry : entries)
                {
                    contents += "    - $asset:\n";
                    contents += "        type: " + quote(entry.Type) + '\n';
                    contents += "        guid: " + entry.Guid + '\n';
                }
            }
        }
        if (contents.size() > kMaxSettingsBytes)
        {
            throw std::runtime_error("Build settings exceed the size limit.");
        }
        WriteSettingsDocument(m_settingsPath, contents);
    }

    const std::vector<BuildSettingsWindow::AssetEntry>& BuildSettingsWindow::GetEntries() const noexcept
    {
        if (!m_showAdditionalAssets)
        {
            return m_settings.Scenes;
        }
        static const std::vector<AssetEntry> kEmpty;
        const auto entries = m_settings.AdditionalAssets.find(m_packageTarget);
        return entries != m_settings.AdditionalAssets.end() ? entries->second : kEmpty;
    }

    void BuildSettingsWindow::UpdateListMode()
    {
        m_labels[static_cast<std::size_t>(Action::ToggleAdditionalAssets)]->SetText(
            m_showAdditionalAssets ? String(u"Scenes in Build") : String(u"Additional Assets"));
        m_labels[static_cast<std::size_t>(Action::AddSelectedScene)]->SetText(
            m_showAdditionalAssets ? String(u"Add Selected Asset") : String(u"Add Selected Scene"));
        m_status->SetText(m_showAdditionalAssets
            ? String::Format(u"Additional Assets for {}", std::filesystem::path(m_packageTarget).u16string())
            : String(u"Scenes in Build"));
    }

    void BuildSettingsWindow::OnOpen()
    {
        InvalidatePaint();
        m_canEdit = false;
        m_settings = {};
        m_list->SetSelectedRow(std::nullopt);
        m_list->ScrollToStart();
        try
        {
            m_settings = LoadSettings();
            RefreshScenePaths();
            UpdateListMode();
            m_canEdit = true;
        }
        catch (const std::exception& error)
        {
            PlatformProcess::WriteError(error.what());
            m_list->SetRows({});
            m_status->SetText(String(u"Could not read build settings. See the editor log."));
        }
    }

    void BuildSettingsWindow::RefreshScenePaths()
    {
        InvalidatePaint();
        const auto selected = m_list->GetSelectedRow();
        if (!GetEntries().empty())
        {
            (void)m_assets.Refresh();
        }
        RebuildRows();
        m_list->SetSelectedRow(selected);
    }

    void BuildSettingsWindow::Click(float x, float y, const fs::path& openScene, const fs::path& selectedAsset,
        const PlatformApplication* owner)
    {
        InvalidatePaint();
        const auto point = RootToLayout(SlatePoint
        {
            x, y,
        });
        for (std::size_t index = 0; index < m_platforms.size(); ++index)
        {
            if (m_platforms[index].Bounds.Contains(point.X, point.Y))
            {
                if (!IsBuilding() && index != m_selectedPlatform)
                {
                    m_selectedPlatform = index;
                    if (m_canEdit)
                    {
                        UpdateListMode();
                    }
                }
                return;
            }
        }
        for (std::size_t index = 0; index < m_buttons.size(); ++index)
        {
            if (m_buttons[index].Contains(point.X, point.Y))
            {
                const auto action = static_cast<Action>(index);
                if (action == Action::Build || action == Action::BuildAndRun)
                {
                    if (owner && CanEdit(action))
                    {
                        StartBuild(*owner, action == Action::BuildAndRun);
                    }
                }
                else
                {
                    Apply(action, openScene, selectedAsset);
                }
                return;
            }
        }
        if (const auto row = m_list->HitTest(x, y); row && !IsBuilding())
        {
            m_list->SetSelectedRow(row);
            UpdateListMode();
        }
    }

    bool BuildSettingsWindow::Scroll(float vertical) noexcept
    {
        const bool changed = m_list->Scroll(vertical);
        if (changed)
        {
            InvalidatePaint();
        }
        return changed;
    }

    bool BuildSettingsWindow::CanEdit(Action action) const noexcept
    {
        if (!m_canEdit || IsBuilding())
        {
            return false;
        }
        if (action == Action::Build || action == Action::BuildAndRun)
        {
            if (!m_buildService)
            {
                return false;
            }
            const auto& choice = m_platforms[m_selectedPlatform];
            return choice.CanBuild && (action == Action::Build || choice.Platform == PackagePlatform::Desktop);
        }
        if (action == Action::ToggleAdditionalAssets)
        {
            return !m_packageTarget.empty();
        }
        if (action == Action::AddOpenScene || action == Action::AddSelectedScene)
        {
            return (action != Action::AddOpenScene || !m_showAdditionalAssets) && GetEntries().size() < kMaxEntries;
        }
        const auto row = m_list->GetSelectedRow();
        return row && (action != Action::MoveUp || *row > 0) &&
            (action != Action::MoveDown || *row + 1 < GetEntries().size());
    }

    void BuildSettingsWindow::StartBuild(const PlatformApplication& owner, bool run)
    {
        try
        {
            const auto& choice = m_platforms[m_selectedPlatform];
            const auto destination = owner.ShowBuildFolderDialog(m_projectRoot);
            if (destination && m_buildService->StartPackage(EditorText
            {
                .Value = String(destination->u16string()),
            }, choice.Platform, run))
            {
                m_buildTitle->SetText(String::Format(u"Packaging for {}", choice.Label->GetText()));
                m_buildState = PackageBuildState::Idle;
                UpdateBuildState();
            }
        }
        catch (const std::exception& error)
        {
            PlatformProcess::WriteError(error.what());
            m_status->SetText(String(u"Could not start the build. See the editor log."));
        }
    }

    bool BuildSettingsWindow::IsBuilding() const noexcept
    {
        return m_buildState == PackageBuildState::Running || m_buildState == PackageBuildState::Cancelling;
    }

    void BuildSettingsWindow::CancelBuild()
    {
        if (m_buildState == PackageBuildState::Running)
        {
            m_buildService->CancelPackage();
            UpdateBuildState();
        }
    }

    bool BuildSettingsWindow::PollBuild()
    {
        const auto now = std::chrono::steady_clock::now();
        if (IsBuilding() && now >= m_nextBuildPoll)
        {
            const auto previousState = m_buildState;
            const auto previousStage = m_buildStage;
            m_nextBuildPoll = now + std::chrono::milliseconds(100);
            UpdateBuildState();
            return previousState != m_buildState || previousStage != m_buildStage;
        }
        return false;
    }

    void BuildSettingsWindow::UpdateBuildState()
    {
        const auto state = m_buildService->GetBuildState();
        const auto stage = state == PackageBuildState::Running ? m_buildService->GetBuildStage() : m_buildStage;
        if (state == m_buildState && stage == m_buildStage)
        {
            return;
        }
        m_buildState = state;
        m_buildStage = stage;
        InvalidatePaint();
        switch (state)
        {
        case PackageBuildState::Idle:
            break;
        case PackageBuildState::Running:
        {
            const char16_t* label = u"Starting BuildTool...";
            switch (stage)
            {
            case PackageBuildStage::StartBuildTool:
                break;
            case PackageBuildStage::EvaluateProject:
                label = u"Reading project and build rules...";
                break;
            case PackageBuildStage::WaitForBuildSlot:
                label = u"Waiting for another build to finish...";
                break;
            case PackageBuildStage::PrepareBuild:
                label = u"Preparing code, shaders and build tasks...";
                break;
            case PackageBuildStage::BuildPlayer:
                label = u"Building the game executable...";
                break;
            case PackageBuildStage::PackageAssets:
                label = u"Cooking assets and writing the package...";
                break;
            case PackageBuildStage::LaunchPlayer:
                label = u"Launching the game...";
                break;
            }
            m_buildStageLabel->SetText(String(label));
            break;
        }
        case PackageBuildState::Cancelling:
            m_buildStageLabel->SetText(String(u"Cancelling and cleaning up..."));
            break;
        case PackageBuildState::Succeeded:
            m_status->SetText(String::Format(u"{} build completed.", m_platforms[m_selectedPlatform].Label->GetText()));
            break;
        case PackageBuildState::Launched:
            m_status->SetText(String(u"Build completed. Game launched."));
            break;
        case PackageBuildState::Failed:
            m_status->SetText(String(u"Build failed. See Artifacts/Editor/PlayerBuild.log."));
            break;
        case PackageBuildState::LaunchFailed:
            m_status->SetText(String(u"Build completed, but launch failed. See PlayerBuild.log."));
            break;
        case PackageBuildState::Cancelled:
            m_status->SetText(String(u"Build cancelled."));
            break;
        }
    }

    void BuildSettingsWindow::Apply(Action action, const fs::path& openScene, const fs::path& selectedAsset)
    {
        if (!CanEdit(action))
        {
            return;
        }

        try
        {
            if (action == Action::ToggleAdditionalAssets)
            {
                m_showAdditionalAssets = !m_showAdditionalAssets;
                m_list->SetSelectedRow(std::nullopt);
                m_list->ScrollToStart();
                RefreshScenePaths();
                UpdateListMode();
                return;
            }

            auto nextSettings = m_settings;
            auto& next = m_showAdditionalAssets ? nextSettings.AdditionalAssets[m_packageTarget] : nextSettings.Scenes;
            auto row = m_list->GetSelectedRow();
            if (action == Action::AddOpenScene || action == Action::AddSelectedScene)
            {
                const auto& candidate = action == Action::AddOpenScene ? openScene : selectedAsset;
                if (candidate.empty() || candidate.extension() != ".libeasset")
                {
                    m_status->SetText(action == Action::AddOpenScene ? String(u"Save the open scene first.") :
                        m_showAdditionalAssets ? String(u"Select an asset in the Project panel.") :
                            String(u"Select a scene in the Project panel."));
                    return;
                }
                const auto path = fs::canonical(candidate);
                const auto relative = path.lexically_relative(fs::canonical(m_assetRoot));
                if (relative.empty() || relative.is_absolute() || *relative.begin() == "..")
                {
                    m_status->SetText(String(u"Choose an asset in the project's Assets folder."));
                    return;
                }

                const auto metadata = LoadAssetMetadata(path);
                (void)m_assets.Refresh();
                const bool isScene = metadata.Type == kSceneAssetType;
                if (isScene == m_showAdditionalAssets || m_assets.FindPath(metadata.Guid) != path)
                {
                    m_status->SetText(m_showAdditionalAssets ? String(u"Choose a registered project asset other than a scene.") :
                        String(u"Choose a project scene with a unique asset GUID."));
                    return;
                }

                const auto existing = std::ranges::find(next, metadata.Guid, &AssetEntry::Guid);
                if (existing != next.end())
                {
                    row = static_cast<std::size_t>(existing - next.begin());
                    m_list->SetSelectedRow(row);
                    m_list->RevealRow(*row);
                    m_status->SetText(String(u"This asset is already in the list."));
                    return;
                }
                row = next.size();
                next.emplace_back(metadata.Type, metadata.Guid);
            }
            else if (action == Action::Remove)
            {
                next.erase(next.begin() + *row);
                row = next.empty() ? std::nullopt : std::optional(std::min(*row, next.size() - 1));
            }
            else
            {
                const auto destination = action == Action::MoveUp ? *row - 1 : *row + 1;
                std::swap(next[*row], next[destination]);
                row = destination;
            }

            if (LoadSettings() != m_settings)
            {
                OnOpen();
                m_status->SetText(String(u"Build settings changed on disk. Review the list and try again."));
                return;
            }
            if (m_showAdditionalAssets && next.empty())
            {
                nextSettings.AdditionalAssets.erase(m_packageTarget);
            }
            SaveSettings(nextSettings);
            m_settings = std::move(nextSettings);
            RebuildRows();
            m_list->SetSelectedRow(row);
            if (row)
            {
                m_list->RevealRow(*row);
            }
            m_status->SetText(String(u"Saved to ProjectSettings/BuildSettings.yaml"));
        }
        catch (const std::exception& error)
        {
            PlatformProcess::WriteError(error.what());
            m_status->SetText(String(u"Could not save build settings. See the editor log."));
        }
    }
}
