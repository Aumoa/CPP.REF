#pragma once

#include "AssetRegistry.h"
#include "EditorWindow.h"
#include "ListView.h"
#include <array>
#include <filesystem>
#include "BuildSettingsWindow.generated.h"

namespace libe
{
    LIBECLASS()
    class BuildSettingsWindow final : public EditorWindow
    {
        GENERATED_BODY()

    public:
        explicit BuildSettingsWindow(const std::filesystem::path& projectRoot);

        void Click(float x, float y, const std::filesystem::path& openScene, const std::filesystem::path& selectedAsset);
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
            Count,
        };

        static constexpr auto kActionCount = static_cast<std::size_t>(Action::Count);

        void RebuildRows();
        std::vector<std::string> LoadScenes() const;
        bool CanEdit(Action action) const noexcept;
        void Apply(Action action, const std::filesystem::path& openScene, const std::filesystem::path& selectedAsset);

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
        bool m_canEdit = false;
    };
}
