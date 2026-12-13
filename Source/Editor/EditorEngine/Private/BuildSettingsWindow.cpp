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

    namespace
    {
        namespace fs = std::filesystem;
        constexpr auto kMaxSettingsBytes = 1024 * 1024;
        constexpr auto kMaxScenes = 4096;

        std::vector<std::string> ReadScenes(const fs::path& path)
        {
            if (!fs::exists(fs::symlink_status(path)))
            {
                return {};
            }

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

            const auto root = ParseAssetYaml(contents);
            const auto& fields = root.Children;
            if (root.Type != YamlKind::Mapping || fields.size() != 4)
            {
                throw std::runtime_error("Expected version and scenes in " + path.string());
            }

            const auto getField = [&](std::string_view name) -> const YamlNode&
            {
                for (std::size_t index = 0; index < fields.size(); index += 2)
                {
                    if (fields[index].Type == YamlKind::Scalar && fields[index].Text == name)
                    {
                        return fields[index + 1];
                    }
                }
                throw std::runtime_error("Missing field in " + path.string() + ": " + std::string(name));
            };
            const auto& version = getField("version");
            const auto& scenes = getField("scenes");
            if (version.Type != YamlKind::Scalar || version.Text != "1" || scenes.Type != YamlKind::Sequence ||
                scenes.Children.size() > kMaxScenes)
            {
                throw std::runtime_error("Expected version 1 and a bounded scene GUID sequence in " + path.string());
            }

            std::vector<std::string> result;
            result.reserve(scenes.Children.size());
            std::set<std::string_view> seen;
            for (const auto& scene : scenes.Children)
            {
                if (scene.Type != YamlKind::Scalar || !IsAssetGuid(scene.Text) || !seen.insert(scene.Text).second)
                {
                    throw std::runtime_error("Expected unique scene GUIDs in " + path.string());
                }
                result.push_back(scene.Text);
            }
            return result;
        }

        void WriteScenes(const fs::path& path, const std::vector<std::string>& scenes)
        {
            auto temporary = path;
            temporary += "." + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".tmp";
            try
            {
                fs::create_directories(path.parent_path());
                std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
                file.exceptions(std::ios::failbit | std::ios::badbit);
                file << "version: 1\n";
                if (scenes.empty())
                {
                    file << "scenes: []\n";
                }
                else
                {
                    file << "scenes:\n";
                    for (const auto& guid : scenes)
                    {
                        file << "  - " << guid << '\n';
                    }
                }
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

    std::vector<std::string> BuildSettingsWindow::LoadScenes() const
    {
        const auto& path = fs::exists(fs::symlink_status(m_settingsPath)) ? m_settingsPath : m_legacySettingsPath;
        return ReadScenes(path);
    }

    void BuildSettingsWindow::OnOpen()
    {
        InvalidatePaint();
        m_canEdit = false;
        m_scenes.clear();
        m_list->SetSelectedRow(std::nullopt);
        m_list->ScrollToStart();
        try
        {
            m_scenes = LoadScenes();
            RefreshScenePaths();
            m_status->SetText(String(u"Scenes in Build"));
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
        if (!m_scenes.empty())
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
                        m_status->SetText(String(u"Scenes in Build"));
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
            m_status->SetText(String(u"Scenes in Build"));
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
        if (action == Action::AddOpenScene || action == Action::AddSelectedScene)
        {
            return m_scenes.size() < kMaxScenes;
        }
        const auto row = m_list->GetSelectedRow();
        return row && (action != Action::MoveUp || *row > 0) &&
            (action != Action::MoveDown || *row + 1 < m_scenes.size());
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
            auto next = m_scenes;
            auto row = m_list->GetSelectedRow();
            if (action == Action::AddOpenScene || action == Action::AddSelectedScene)
            {
                const auto& candidate = action == Action::AddOpenScene ? openScene : selectedAsset;
                if (candidate.empty() || candidate.extension() != ".libeasset")
                {
                    m_status->SetText(action == Action::AddOpenScene ? String(u"Save the open scene first.") :
                        String(u"Select a scene in the Project panel."));
                    return;
                }
                const auto path = fs::canonical(candidate);
                const auto relative = path.lexically_relative(fs::canonical(m_assetRoot));
                if (relative.empty() || relative.is_absolute() || *relative.begin() == "..")
                {
                    m_status->SetText(String(u"Choose a scene in the project's Assets folder."));
                    return;
                }

                const auto metadata = LoadAssetMetadata(path);
                (void)m_assets.Refresh();
                if (metadata.Type != kSceneAssetType || m_assets.FindPath(metadata.Guid) != path)
                {
                    m_status->SetText(String(u"Choose a project scene with a unique asset GUID."));
                    return;
                }

                const auto existing = std::ranges::find(next, metadata.Guid);
                if (existing != next.end())
                {
                    row = static_cast<std::size_t>(existing - next.begin());
                    m_list->SetSelectedRow(row);
                    m_list->RevealRow(*row);
                    m_status->SetText(String(u"This scene is already in the build."));
                    return;
                }
                row = next.size();
                next.push_back(metadata.Guid);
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

            if (LoadScenes() != m_scenes)
            {
                OnOpen();
                m_status->SetText(String(u"Build settings changed on disk. Review the list and try again."));
                return;
            }
            WriteScenes(m_settingsPath, next);
            m_scenes = std::move(next);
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
