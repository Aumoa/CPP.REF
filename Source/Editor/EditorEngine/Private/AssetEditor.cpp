#include "AssetEditor.h"
#include "AssetMetadata.h"
#include "MaterialFile.h"
#include "PlatformProcess.h"
#include "PropertyDrawer.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace libe
{
    AssetEditorRegistry::AssetEditorRegistry()
    {
        Register(std::string(kMaterialAssetType), [](AssetRegistry& assets, std::string_view guid,
            const std::filesystem::path& root)
        {
            return std::make_unique<MaterialAssetEditor>(assets, assets.LoadMaterial(guid), root);
        });
    }

    void AssetEditorRegistry::Register(std::string assetType, Factory factory)
    {
        [[maybe_unused]] const bool added = m_factories.emplace(std::move(assetType), std::move(factory)).second;
        check(added);
    }

    std::unique_ptr<AssetEditor> AssetEditorRegistry::Create(std::string_view assetType, AssetRegistry& assets,
        std::string_view guid, const std::filesystem::path& writableRoot) const
    {
        const auto entry = m_factories.find(assetType);
        return entry == m_factories.end() ? nullptr : entry->second(assets, guid, writableRoot);
    }

    MaterialAssetEditor::MaterialAssetEditor(AssetRegistry& assets, SharedRef<Material> material,
        std::filesystem::path writableRoot)
        : m_assets(assets), m_material(std::move(material)), m_writableRoot(std::move(writableRoot)), m_saved(Capture())
    {
    }

    bool MaterialAssetEditor::Snapshot::operator==(const Snapshot& other) const noexcept
    {
        return ShaderValue.AsPtr() == other.ShaderValue.AsPtr() && Values == other.Values &&
            Reflectance.Roughness == other.Reflectance.Roughness && Reflectance.Metallic == other.Reflectance.Metallic;
    }

    MaterialAssetEditor::Snapshot MaterialAssetEditor::Capture() const
    {
        return Snapshot
        {
            m_material->GetShader(), m_material->GetValues(), m_material->GetReflectance(),
        };
    }

    void MaterialAssetEditor::Apply(const Snapshot& snapshot)
    {
        m_schemaChanged |= m_material->GetShader().AsPtr() != snapshot.ShaderValue.AsPtr();
        m_material->SetSurface(snapshot.ShaderValue, snapshot.Values, snapshot.Reflectance);
        m_status = String();
    }

    std::filesystem::path MaterialAssetEditor::GetPath() const
    {
        const auto path = m_assets.FindPath(m_material->GetGuid());
        if (!path)
        {
            throw std::runtime_error("Material is missing or ambiguous. Refresh the asset registry.");
        }
        return *path;
    }

    bool MaterialAssetEditor::IsWritable() const
    {
        namespace fs = std::filesystem;
        std::error_code error;
        const auto path = m_assets.FindPath(m_material->GetGuid());
        if (!path || m_writableRoot.empty())
        {
            return false;
        }
        const auto canonical = fs::canonical(*path, error);
        if (error)
        {
            return false;
        }
        const auto root = fs::canonical(m_writableRoot, error);
        const auto relative = canonical.lexically_relative(root);
        return !error && !relative.empty() && !relative.is_absolute() && *relative.begin() != "..";
    }

    bool MaterialAssetEditor::IsDirty() const
    {
        return !(Capture() == m_saved);
    }

    void MaterialAssetEditor::Save()
    {
        try
        {
            if (!IsWritable())
            {
                throw std::runtime_error("Only game-owned Materials can be saved by this editor.");
            }
            const auto saved = Capture();
            SaveMaterial(GetPath(), *m_material);
            m_saved = saved;
            m_status = String(u"Saved");
        }
        catch (const std::exception& error)
        {
            m_status = String(u"Save failed; changes retained. See log.");
            PlatformProcess::WriteError(error.what());
        }
    }

    void MaterialAssetEditor::Revert()
    {
        Apply(m_saved);
        m_schemaChanged = true;
        m_status = String(u"Reverted to last saved values");
    }

    bool MaterialAssetEditor::ConsumeSchemaChange() noexcept
    {
        return std::exchange(m_schemaChanged, false);
    }

    std::vector<PropertiesEditor::Choice> MaterialAssetEditor::GetShaders()
    {
        std::vector<PropertiesEditor::Choice> choices;
        try
        {
            for (const auto& guid : m_assets.FindAssets(kShaderAssetType))
            {
                const auto path = m_assets.FindPath(guid);
                choices.push_back(PropertiesEditor::Choice
                {
                    .Label = String(path->stem().u16string()),
                    .Select = [this, guid]
                    {
                        try
                        {
                            const auto shader = m_assets.LoadShader(guid);
                            const auto previous = m_material->GetShader()->GetProperties();
                            SurfacePropertyValues values{};
                            const auto properties = shader->GetProperties();
                            for (std::size_t index = 0; index < properties.size(); ++index)
                            {
                                const auto& property = properties[index];
                                const auto match = std::ranges::find(previous, property.Name, &SurfaceProperty::Name);
                                values[index] = match != previous.end() && match->ComponentCount == property.ComponentCount ?
                                    m_material->GetValues()[static_cast<std::size_t>(match - previous.begin())] : property.Default;
                            }
                            Apply(Snapshot{shader, values, m_material->GetReflectance()});
                        }
                        catch (const std::exception& error)
                        {
                            m_status = String(u"Shader could not be loaded; build the target first. See log.");
                            PlatformProcess::WriteError(error.what());
                        }
                    },
                });
            }
        }
        catch (const std::exception& error)
        {
            m_status = String(u"Could not list Shaders. Refresh assets and see log.");
            PlatformProcess::WriteError(error.what());
        }
        return choices;
    }

    void MaterialAssetEditor::Build(PropertiesEditor& view, const PropertyDrawerRegistry& drawers)
    {
        const bool writable = IsWritable();
        view.AddSection(m_material->GetName() + String(u" (Material)"));
        view.AddReadOnlyText(String(u"State"),
        {
            .Read = [this, writable]
            {
                if (!writable)
                {
                    return String(u"Read only (outside project Assets)");
                }
                if (!m_status.IsEmpty())
                {
                    return m_status;
                }
                return String(IsDirty() ? u"Modified (not saved)" : u"Saved");
            },
            .Write = {},
        });
        const auto shaderPath = m_assets.FindPath(m_material->GetShader()->GetGuid());
        const auto shaderLabel = shaderPath ? String(shaderPath->stem().u16string()) : String(u"Unknown");
        view.AddReadOnlyText(String(u"Shader"),
        {
            .Read = [shaderLabel]
            {
                return shaderLabel;
            },
            .Write = {},
        });
        if (writable)
        {
            view.AddMenu(String(u"Change Shader..."), [this]
            {
                return GetShaders();
            });
        }

        auto readState = [this]
        {
            return Capture();
        };
        view.Observe([this, previous = Capture(), status = m_status]() mutable
        {
            auto current = Capture();
            const bool changed = !(current == previous) || status != m_status;
            previous = std::move(current);
            status = m_status;
            return changed;
        });

        const auto properties = m_material->GetShader()->GetProperties();
        constexpr const char16_t* kChannels[]
        {
            u"R", u"G", u"B", u"A",
        };
        for (std::size_t index = 0; index < properties.size(); ++index)
        {
            const auto& property = properties[index];
            const String label(std::u16string(property.Name.begin(), property.Name.end()));
            std::vector<PropertiesEditor::NumberField> fields;
            for (uint32_t channel = 0; channel < property.ComponentCount; ++channel)
            {
                auto read = [this, index, channel]
                {
                    return m_material->GetValues()[index][channel];
                };
                if (!writable)
                {
                    view.AddReadOnlyText(label + String(u" ") + String(kChannels[channel]),
                    {
                        .Read = [read]
                        {
                            return String::Format(u"{}", read());
                        },
                        .Write = {},
                    });
                    continue;
                }
                fields.push_back(PropertiesEditor::NumberField
                {
                    .Label = property.ComponentCount == 1 ? String() : String(kChannels[channel]),
                    .Binding = PropertiesEditor::NumberBinding<float>
                    {
                        .Read = read,
                        .Write = [this, index, channel](float value)
                        {
                            if (std::isfinite(value))
                            {
                                auto state = Capture();
                                state.Values[index][channel] = value;
                                Apply(state);
                            }
                        },
                    },
                    .DragStep = 0.01,
                    .CaptureRestore = [this, readState]() -> PropertiesEditor::Restore
                    {
                        return [this, state = readState()]
                        {
                            Apply(state);
                        };
                    },
                });
            }
            if (writable)
            {
                view.AddRow(label, std::move(fields));
            }
        }

        view.AddSection(String(u"Surface"));
        for (bool metallic : {false, true})
        {
            const String label(metallic ? u"Metallic" : u"Roughness");
            auto read = [this, metallic]
            {
                const auto reflectance = m_material->GetReflectance();
                return metallic ? reflectance.Metallic : reflectance.Roughness;
            };
            if (!writable)
            {
                view.AddReadOnlyText(label,
                {
                    .Read = [read]
                    {
                        return String::Format(u"{}", read());
                    },
                    .Write = {},
                });
                continue;
            }
            TypedPropertyHandle<float> field([read]() -> std::optional<float>
            {
                return read();
            }, [this, metallic](const float& value)
            {
                if (std::isfinite(value))
                {
                    auto state = Capture();
                    (metallic ? state.Reflectance.Metallic : state.Reflectance.Roughness) = std::clamp(value, 0.0f, 1.0f);
                    Apply(state);
                }
            });
            field.Label = label;
            drawers.Build(view, field);
        }
        if (writable)
        {
            view.AddButton(String(u"Save Asset"), [this]
            {
                Save();
            });
            view.AddButton(String(u"Revert Asset"), [this]
            {
                Revert();
            });
        }
    }
}
