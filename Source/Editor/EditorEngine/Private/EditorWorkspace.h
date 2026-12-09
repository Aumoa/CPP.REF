#pragma once

#include "ActorInspector.h"
#include "BuildSettingsWindow.h"
#include "EditorTabGroup.h"
#include "Panel.h"
#include "PropertiesEditor.h"
#include "ProjectBrowser.h"
#include "ScriptComponentInspectorBridge.h"
#include "TextBlock.h"
#include "WindowDesc.h"
#include <filesystem>
#include <optional>
#include "EditorWorkspace.generated.h"

namespace libe
{
    class Engine;

    LIBECLASS()
    class ProjectBrowserWindow final : public EditorWindow
    {
        GENERATED_BODY()

    public:
        explicit ProjectBrowserWindow(const std::filesystem::path& projectRoot);
        ProjectBrowser& GetBrowser() noexcept;
        const ProjectBrowser& GetBrowser() const noexcept;
        virtual void OnDeactivate() override;
        virtual void PaintContent(SlatePaintContext& draws) const override;

    protected:
        virtual void ArrangeChildren(const SlateRect& bounds) noexcept override;

    private:
        mutable ProjectBrowser m_browser;
    };

    LIBECLASS()
    class EditorRowsWindow : public EditorWindow
    {
        GENERATED_BODY()

    public:
        void SetRow(std::size_t index, String text);
        void ClearRows() noexcept;

    protected:
        const std::vector<SharedPtr<TextBlock>>& GetRows() const noexcept;

    private:
        std::vector<SharedPtr<TextBlock>> m_rows;
    };

    LIBECLASS()
    class OutlinerWindow final : public EditorRowsWindow
    {
        GENERATED_BODY()

    public:
        void SetSceneName(String name);
        void SetRowDepths(std::vector<uint32_t> depths);
        std::optional<std::size_t> GetRowAt(float x, float y, std::size_t rowCount) const noexcept;
        bool HitsSceneRoot(float x, float y) const noexcept;
        uint32_t GetDropDepth(float x, std::size_t row) const noexcept;
        bool HitsRowEdge(float y) const noexcept;
        bool ScrollRows(int rows) noexcept;
        bool RevealRow(std::size_t row) noexcept;
        void SetHighlightedRow(std::optional<std::size_t> row) noexcept;
        void SetParentDropRow(std::optional<std::size_t> row) noexcept;
        virtual void PaintContent(SlatePaintContext& draws) const override;

    private:
        std::size_t GetVisibleRowCount() const noexcept;

        SharedPtr<TextBlock> m_sceneLabel;
        std::size_t m_firstVisibleRow = 0;
        std::optional<std::size_t> m_highlighted;
        // The scene heading is row zero, followed by the Actor rows.
        std::optional<std::size_t> m_parentDropRow;
        std::vector<uint32_t> m_depths;
    };

    LIBECLASS()
    class PropertiesWindow final : public EditorRowsWindow
    {
        GENERATED_BODY()

    public:
        void Prepare();
        PropertiesEditor& GetEditor() noexcept;
        std::size_t FindTextCaret(std::u16string_view text, float fieldX, float clickX, bool alreadyFocused) const;
        virtual void OnDeactivate() override;
        virtual void PaintContent(SlatePaintContext& draws) const override;

    private:
        PropertiesEditor m_editor;
        SharedPtr<TextBlock> m_caretPrefix;
        mutable int32_t m_textScroll = 0;
    };

    class ScriptActorFactory;

    LIBECLASS()
    class EditorWorkspace final : public Object
    {
        GENERATED_BODY()

    public:
        LIBEFUNCTION()
        void AddActorProperty(int property);
        LIBEFUNCTION()
        void SetLayoutPath(const EditorText& path);
        LIBEFUNCTION()
        void SetProjectRoot(const EditorText& path);
        LIBEFUNCTION()
        void SetBuildService(const SharedRef<EditorBuildService>& service);
        LIBEFUNCTION()
        void SetScriptActorFactory(const SharedRef<ScriptActorFactory>& factory);
        LIBEFUNCTION()
        void SetComponentInspectorBridge(const SharedRef<ScriptComponentInspectorBridge>& bridge);
        LIBEFUNCTION()
        void SetActorPropertyDrawer(int property, int selectionKind, const SharedRef<InspectorDrawerLayout>& layout);
        LIBEFUNCTION()
        void Install(const SharedRef<Widget>& root, const SharedRef<EditorTabGroup>& outliner,
            const SharedRef<EditorTabGroup>& viewport, const SharedRef<EditorTabGroup>& properties,
            const SharedRef<EditorTabGroup>& project, bool openNewScene);

    private:
        ActorInspector m_inspector;
        SharedPtr<ScriptActorFactory> m_scriptActorFactory;
        SharedPtr<ScriptComponentInspectorBridge> m_componentInspectorBridge;
        std::filesystem::path m_layoutPath;
        std::filesystem::path m_projectRoot;
        SharedPtr<EditorBuildService> m_buildService;
    };

    std::optional<WindowPlacement> GetEditorWindowPlacement() noexcept;
    void ConfigureEditorWorkspace(Engine& engine);
}
