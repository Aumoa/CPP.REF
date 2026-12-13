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
        const auto read = [property, assets = m_assets]
        {
            const auto value = property.Read();
            if (!value || !*value)
            {
                return String(u"None");
            }
            if (const auto registry = assets.lock())
            {
                if (const auto path = registry->FindPath(value->GetGuid()))
                {
                    return String(path->stem().u16string());
                }
            }
            const auto& guid = value->GetGuid();
            return String(u"Missing: ") + String(std::u16string(guid.begin(), guid.end()));
        };
        view.AddText(property.Label,
        {
            .Read = read,
            .Write = {},
        });
        view.Observe([read, previous = read()]() mutable
        {
            const auto current = read();
            return std::exchange(previous, current) != current;
        });
        view.AddMenu(String(u"Choose ") + property.Label, [property, assets = m_assets]
        {
            std::vector<PropertiesEditor::Choice> choices;
            choices.push_back(PropertiesEditor::Choice
            {
                .Label = String(u"None"),
                .Select = [property]
                {
                    property.Write(AssetRef<Material>());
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
                            .Select = [property, value = AssetRef<Material>(guid)]
                            {
                                property.Write(value);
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
