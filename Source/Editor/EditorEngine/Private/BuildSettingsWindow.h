#pragma once

#include "AssetRegistry.h"
#include "EditorText.h"
#include "EditorWindow.h"
#include "ListView.h"
#include <array>
#include <chrono>
#include <filesystem>
#include <map>
#include "BuildSettingsWindow.generated.h"

namespace libe
{
    class PlatformApplication;

    LIBEENUM()
    enum class PackagePlatform : int32_t
    {
        Desktop,
        Android,
        Ios,
        IosSimulator,
    };

    LIBEENUM()
    enum class PackageBuildState : int32_t
    {
        Idle,
        Running,
        Cancelling,
        Succeeded,
        Launched,
        Failed,
        LaunchFailed,
        Cancelled,
    };

    LIBEENUM()
    enum class PackageBuildStage : int32_t
    {
        StartBuildTool,
        EvaluateProject,
        WaitForBuildSlot,
        PrepareBuild,
        BuildPlayer,
        PackageAssets,
        LaunchPlayer,
    };

    LIBECLASS()
    class EditorBuildService : public Object
    {
        GENERATED_BODY()

    public:
        LIBEFUNCTION()
        virtual bool StartRefresh();
        LIBEFUNCTION()
        virtual bool StartPackage(const EditorText& output, PackagePlatform platform, bool run);
        LIBEFUNCTION()
        virtual PackageBuildState GetBuildState();
        LIBEFUNCTION()
        virtual PackageBuildStage GetBuildStage();
        LIBEFUNCTION()
        virtual void CancelPackage();

        LIBEFUNCTION()
        void SetPackageTarget(const EditorText& target);
        const String& GetPackageTarget() const noexcept;

    private:
        String m_packageTarget;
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
        bool PollBuild();
        bool IsBuilding() const noexcept;
        void CancelBuild();
        void PaintBuildModal(SlatePaintContext& draws, const SlateRect& bounds) const;
        static SlateRect GetCancelBounds(const SlateRect& bounds) noexcept;
        bool Scroll(float vertical) noexcept;
        void RefreshScenePaths();
        virtual void OnOpen() override;
        virtual void PaintContent(SlatePaintContext& draws) const override;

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
            ToggleAdditionalAssets,
            Count,
        };

        static constexpr auto kActionCount = static_cast<std::size_t>(Action::Count);

        struct PlatformChoice
        {
            PackagePlatform Platform;
            SharedRef<TextBlock> Label;
            SharedRef<TextBlock> Details;
            bool CanBuild;
            SlateRect Bounds;
        };

        struct AssetEntry
        {
            std::string Type;
            std::string Guid;
            bool operator==(const AssetEntry&) const = default;
        };

        struct Settings
        {
            std::vector<AssetEntry> Scenes;
            std::map<std::string, std::vector<AssetEntry>> AdditionalAssets;
            bool operator==(const Settings&) const = default;
        };

        void RebuildRows();
        Settings LoadSettings() const;
        void SaveSettings(const Settings& settings) const;
        const std::vector<AssetEntry>& GetEntries() const noexcept;
        void UpdateListMode();
        bool CanEdit(Action action) const noexcept;
        void Apply(Action action, const std::filesystem::path& openScene, const std::filesystem::path& selectedAsset);
        void StartBuild(const PlatformApplication& owner, bool run);
        void UpdateBuildState();

        std::filesystem::path m_projectRoot;
        std::filesystem::path m_assetRoot;
        std::filesystem::path m_settingsPath;
        std::filesystem::path m_legacySettingsPath;
        AssetRegistry m_assets;
        Settings m_settings;
        std::string m_packageTarget;
        bool m_showAdditionalAssets = false;
        SharedRef<ListView> m_list;
        SharedRef<TextBlock> m_status;
        SharedRef<TextBlock> m_buildTitle;
        SharedRef<TextBlock> m_buildStageLabel;
        SharedRef<TextBlock> m_cancelLabel;
        std::array<SharedPtr<TextBlock>, kActionCount> m_labels;
        std::array<SlateRect, kActionCount> m_buttons;
        std::vector<PlatformChoice> m_platforms;
        std::size_t m_selectedPlatform = 0;
        SlateRect m_detailsBounds;
        SlateRect m_statusBounds;
        SharedPtr<EditorBuildService> m_buildService;
        PackageBuildState m_buildState = PackageBuildState::Idle;
        PackageBuildStage m_buildStage = PackageBuildStage::StartBuildTool;
        std::chrono::steady_clock::time_point m_nextBuildPoll;
        bool m_canEdit = false;
    };
}
