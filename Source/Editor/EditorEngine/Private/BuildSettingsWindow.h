#pragma once

#include "AssetRegistry.h"
#include "EditorText.h"
#include "EditorWindow.h"
#include "ListView.h"
#include <array>
#include <chrono>
#include <filesystem>
#include "BuildSettingsWindow.generated.h"

namespace libe
{
    class PlatformApplication;

    LIBECLASS()
    class EditorBuildService : public Object
    {
        GENERATED_BODY()

    public:
        LIBEFUNCTION()
        virtual bool StartPackage(const EditorText& output, bool run);
        LIBEFUNCTION()
        virtual int GetBuildState();
    };

    LIBECLASS()
    class BuildSettingsWindow final : public EditorWindow
    {
        GENERATED_BODY()

    public:
        explicit BuildSettingsWindow(const std::filesystem::path& projectRoot,
            const SharedPtr<EditorBuildService>& buildService = nullptr);

        void Click(float x, float y, const std::filesystem::path& openScene, const std::filesystem::path& selectedAsset,
            const PlatformApplication* owner = nullptr);
        void PollBuild();
        bool Scroll(float vertical) noexcept;
        void RefreshScenePaths();
        virtual void OnOpen() override;
        virtual void PaintContent(std::vector<SlateColorRect>& draws) const override;

    protected:
        virtual void ArrangeChildren(const SlateRect& bounds) noexcept override;

    private:
        enum class Action
        {
            AddOpenScene,
            AddSelectedScene,
            MoveUp,
            MoveDown,
            Remove,
            Build,
            BuildAndRun,
            Count,
        };

        enum class BuildState
        {
            Idle,
            Running,
            Succeeded,
            Launched,
            Failed,
            LaunchFailed,
        };

        static constexpr auto kActionCount = static_cast<std::size_t>(Action::Count);

        void RebuildRows();
        std::vector<std::string> LoadScenes() const;
        bool CanEdit(Action action) const noexcept;
        void Apply(Action action, const std::filesystem::path& openScene, const std::filesystem::path& selectedAsset);
        void StartBuild(const PlatformApplication& owner, bool run);
        void UpdateBuildState();

        std::filesystem::path m_projectRoot;
        std::filesystem::path m_assetRoot;
        std::filesystem::path m_settingsPath;
        std::filesystem::path m_legacySettingsPath;
        AssetRegistry m_assets;
        std::vector<std::string> m_scenes;
        SharedRef<ListView> m_list;
        SharedRef<TextBlock> m_status;
        std::array<SharedPtr<TextBlock>, kActionCount> m_labels;
        std::array<SlateRect, kActionCount> m_buttons;
        SlateRect m_statusBounds;
        SharedPtr<EditorBuildService> m_buildService;
        BuildState m_buildState = BuildState::Idle;
        std::chrono::steady_clock::time_point m_nextBuildPoll;
        bool m_canEdit = false;
    };
}
