#include "PropertyDrawer.h"
#include "AssetRef.h"
#include "AssetRegistry.h"
#include "PlatformProcess.h"
#include "PropertiesEditor.h"
#include "Type.h"
#include <stdexcept>

namespace libe
{
    void PropertyDrawerRegistry::SetAssetRegistry(const std::shared_ptr<AssetRegistry>& assets)
    {
        m_assets = assets;
    }

    void PropertyDrawerRegistry::BuildAssetReference(PropertiesEditor& view,
        const TypedPropertyHandle<AssetRef<Material>>& property) const
    {
        BuildMaterialPicker(view, property.Label, [property]
        {
            const auto value = property.Read();
            return value ? value->GetGuid() : std::string();
        }, [property](std::string_view guid)
        {
            property.Write(AssetRef<Material>(guid));
        });
    }

    void PropertyDrawerRegistry::BuildAssetReference(PropertiesEditor& view,
        const TypedPropertyHandle<SharedPtr<Material>>& property) const
    {
        BuildMaterialPicker(view, property.Label, [property]
        {
            const auto value = property.Read();
            return value && *value ? std::string((*value)->GetGuid()) : std::string();
        }, [property, assets = m_assets](std::string_view guid)
        {
            if (guid.empty())
            {
                property.Write(nullptr);
                return;
            }
            if (const auto registry = assets.lock())
            {
                try
                {
                    property.Write(registry->LoadMaterial(guid));
                }
                catch (const std::exception& error)
                {
                    PlatformProcess::WriteError(error.what());
                }
            }
        });
    }

    void PropertyDrawerRegistry::BuildMaterialPicker(PropertiesEditor& view, const String& label,
        std::function<std::string()> readGuid, std::function<void(std::string_view)> assign) const
    {
        const auto read = [readGuid = std::move(readGuid), assets = m_assets]
        {
            const auto guid = readGuid();
            if (guid.empty())
            {
                return String(u"None");
            }
            if (const auto registry = assets.lock())
            {
                if (const auto path = registry->FindPath(guid))
                {
                    return String(path->stem().u16string());
                }
            }
            return String(u"Missing: ") + String(std::u16string(guid.begin(), guid.end()));
        };
        view.AddText(label,
        {
            .Read = read,
            .Write = {},
        });
        view.Observe([read, previous = read()]() mutable
        {
            const auto current = read();
            return std::exchange(previous, current) != current;
        });
        view.AddMenu(String(u"Choose ") + label, [assign = std::move(assign), assets = m_assets]
        {
            std::vector<PropertiesEditor::Choice> choices;
            choices.push_back(PropertiesEditor::Choice
            {
                .Label = String(u"None"),
                .Select = [assign]
                {
                    assign({});
                },
            });
            if (const auto registry = assets.lock())
            {
                try
                {
                    for (const auto& guid : registry->FindAssets(kMaterialAssetType))
                    {
                        const auto path = registry->FindPath(guid);
                        choices.push_back(PropertiesEditor::Choice
                        {
                            .Label = String(path->stem().u16string()),
                            .Select = [assign, guid]
                            {
                                assign(guid);
                            },
                        });
                    }
                }
                catch (const std::exception& error)
                {
                    PlatformProcess::WriteError(error.what());
                }
            }
            return choices;
        });
    }

    void PropertyDrawerRegistry::RegisterAssembly(const Assembly& assembly)
    {
        const auto* base = PropertyDrawer::StaticType();
        for (const auto* type : assembly.GetTypes())
        {
            if (!base->IsAssignableFrom(*type) || !type->CanCreateInstance())
            {
                continue;
            }

            auto drawer = static_pointer_cast<PropertyDrawer>(type->CreateInstance());
            const auto key = drawer->GetValueType();
            if (!m_drawers.try_emplace(key, std::move(drawer)).second)
            {
                throw std::logic_error("Multiple property drawers were registered for the same value type.");
            }
        }
    }

    void PropertyDrawerRegistry::Build(PropertiesEditor& view, const PropertyHandle& property, DrawField custom) const
    {
        if (custom)
        {
            custom(view, property);
            return;
        }

        if (!TryBuild(view, property))
        {
            throw std::logic_error("No property drawer was registered for the selected value type.");
        }
    }

    bool PropertyDrawerRegistry::TryBuild(PropertiesEditor& view, const PropertyHandle& property) const
    {
        const auto drawer = m_drawers.find(property.GetValueType());
        if (drawer == m_drawers.end())
        {
            return false;
        }
        drawer->second->Build(view, property);
        return true;
    }

    std::type_index FloatPropertyDrawer::GetValueType() const noexcept
    {
        return typeid(float);
    }

    void FloatPropertyDrawer::Build(PropertiesEditor& view, const PropertyHandle& property) const
    {
        BuildNumber(view, property, 0.01);
    }

    void FloatPropertyDrawer::BuildNumber(PropertiesEditor& view, const PropertyHandle& property, double dragStep)
    {
        const auto& number = dynamic_cast<const TypedPropertyHandle<float>&>(property);
        view.AddRow(property.Label,
        {
            PropertiesEditor::NumberField
            {
                .Label = String(),
                .Binding = PropertyDrawerRegistry::Bind(view, number),
                .DragStep = dragStep,
                .CaptureRestore = [number]() -> PropertiesEditor::Restore
                {
                    const auto original = number.Read();
                    return [number, original]
                    {
                        if (original)
                        {
                            number.Write(*original);
                        }
                    };
                },
            },
        });
    }
}
