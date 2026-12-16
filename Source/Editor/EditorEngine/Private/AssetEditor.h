#pragma once

#include "AssetMetadata.h"
#include "AssetRegistry.h"
#include "PropertiesEditor.h"
#include <filesystem>
#include <functional>
#include <map>
#include <memory>

namespace libe
{
    class EditHistory;
    class PropertyDrawerRegistry;

    // One document per opened asset. It outlives selection changes and owns the unsaved edit state.
    class AssetEditor
    {
    public:
        virtual ~AssetEditor() = default;
        virtual void Build(PropertiesEditor& view, const PropertyDrawerRegistry& drawers) = 0;
        virtual bool IsDirty() const = 0;
        virtual void Save() = 0;
        virtual void Revert() = 0;
        virtual bool ConsumeSchemaChange() noexcept = 0;
    };

    class AssetEditorRegistry
    {
    public:
        using Factory = std::function<std::unique_ptr<AssetEditor>(AssetRegistry&, std::string_view,
            const std::filesystem::path&, EditHistory&)>;
        using OpenHandler = std::function<void(const AssetMetadata&, const std::filesystem::path&)>;

        AssetEditorRegistry();
        void Register(std::string assetType, Factory factory);
        std::unique_ptr<AssetEditor> Create(std::string_view assetType, AssetRegistry& assets,
            std::string_view guid, const std::filesystem::path& writableRoot, EditHistory& history) const;
        void RegisterOpenHandler(std::string_view assetType, OpenHandler handler);
        void Open(const AssetMetadata& metadata, const std::filesystem::path& path) const;

    private:
        std::map<std::string, Factory, std::less<>> m_factories;
        std::map<std::string, OpenHandler, std::less<>> m_openHandlers;
    };

    class MaterialAssetEditor final : public AssetEditor
    {
    public:
        MaterialAssetEditor(AssetRegistry& assets, SharedRef<Material> material, std::filesystem::path writableRoot,
            EditHistory& history);

        virtual void Build(PropertiesEditor& view, const PropertyDrawerRegistry& drawers) override;
        virtual bool IsDirty() const override;
        virtual void Save() override;
        virtual void Revert() override;
        virtual bool ConsumeSchemaChange() noexcept override;

    private:
        struct Snapshot
        {
            SharedRef<Shader> Shader_;
            SurfacePropertyValues Values;
            SurfaceReflectance Reflectance;

            bool operator==(const Snapshot& other) const noexcept;
        };

        Snapshot Capture() const;
        void Apply(const Snapshot& snapshot);
        void ApplyEdit(const Snapshot& snapshot);
        void RecordEdit(const Snapshot& before);
        bool IsWritable() const;
        std::filesystem::path GetPath() const;
        std::vector<PropertiesEditor::Choice> GetShaders();

        AssetRegistry& m_assets;
        SharedRef<Material> m_material;
        std::filesystem::path m_writableRoot;
        EditHistory& m_history;
        Snapshot m_saved;
        String m_status;
        bool m_schemaChanged = false;
    };
}
