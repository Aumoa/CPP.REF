#include "ActorInspector.h"
#include "Actor.h"
#include "DirectionalLightComponent.h"
#include "PropertiesEditor.h"
#include "TransformDrawer.h"
#include "WeakPtr.h"
#include <algorithm>
#include <stdexcept>

namespace libe
{
    namespace
    {
        template<class T, class Owner, class Reader, class Writer>
        PropertiesEditor::ValueBinding<T> BindObjectValue(PropertiesEditor& view, const WeakPtr<Owner>& target,
            Reader reader, Writer writer)
        {
            auto read = [target, reader]() -> T
            {
                if (auto object = target.Lock())
                {
                    return std::invoke(reader, *object);
                }
                return T();
            };
            view.Observe([read, displayed = read()]() mutable
            {
                const auto value = read();
                if (value == displayed)
                {
                    return false;
                }
                displayed = value;
                return true;
            });

            return PropertiesEditor::ValueBinding<T>
            {
                .Read = std::move(read),
                .Write = [target, writer](T value)
                {
                    if (auto object = target.Lock())
                    {
                        std::invoke(writer, *object, std::move(value));
                    }
                },
            };
        }

        void BuildTransform(PropertiesEditor& view, const PropertyDrawerRegistry& drawers,
            const WeakPtr<Actor>& target, std::span<const int> fields)
        {
            view.AddSection(String(u"Transform"));
            const TypedPropertyHandle<Transformf> property(
                [target]() -> std::optional<Transformf>
                {
                    if (auto actor = target.Lock())
                    {
                        return actor->GetTransform();
                    }
                    return std::nullopt;
                },
                [target](const Transformf& transform)
                {
                    if (auto actor = target.Lock())
                    {
                        actor->SetTransform(transform);
                    }
                });

            if (fields.empty())
            {
                drawers.Build(view, property);
            }
            else
            {
                TransformDrawer::BuildFields(view, property, fields);
            }
        }

        struct PropertyDefinition
        {
            void (*Build)(PropertiesEditor&, const PropertyDrawerRegistry&, const WeakPtr<Actor>&, std::span<const int>);
            bool (*SupportsField)(int) noexcept;
        };

        // IDs match the authored ActorProperties descriptors in the editor Script assembly.
        constexpr std::array kProperties
        {
            PropertyDefinition
            {
                .Build = &BuildTransform,
                .SupportsField = &TransformDrawer::SupportsField,
            },
        };
    }

    void InspectorDrawerLayout::AddField(int field)
    {
        m_fields.push_back(field);
    }

    std::span<const int> InspectorDrawerLayout::GetFields() const noexcept
    {
        return m_fields;
    }

    void ActorInspector::AddProperty(int property)
    {
        if (property < 0 || static_cast<std::size_t>(property) >= kProperties.size())
        {
            throw std::invalid_argument("Unknown Actor inspector property.");
        }
        if (std::ranges::find(m_properties, property, &Property::Id) != m_properties.end())
        {
            throw std::logic_error("The Actor inspector property is already attached.");
        }

        m_properties.push_back(Property
        {
            .Id = property,
            .Drawers = {},
        });
    }

    void ActorInspector::SetDrawer(int property, int selectionKind, std::span<const int> fields)
    {
        const auto entry = std::ranges::find(m_properties, property, &Property::Id);
        if (entry == m_properties.end())
        {
            throw std::logic_error("Attach the Actor inspector property before overriding its drawer.");
        }
        if (selectionKind < 0 || static_cast<std::size_t>(selectionKind) >= entry->Drawers.size() || fields.empty() ||
            !std::ranges::all_of(fields, kProperties[property].SupportsField))
        {
            throw std::invalid_argument("Invalid Actor inspector drawer scope or field layout.");
        }

        entry->Drawers[selectionKind].assign(fields.begin(), fields.end());
    }

    void ActorInspector::Build(PropertiesEditor& view, const PropertyDrawerRegistry& drawers,
        const WeakPtr<Actor>& target, bool isCamera) const
    {
        auto active = BindObjectValue<bool>(view, target, &Actor::IsActive, &Actor::SetActive);
        auto name = BindObjectValue<String>(view, target, &Actor::GetName, &Actor::SetName);
        view.AddCheckboxAndText(std::move(active), std::move(name));

        for (const auto& property : m_properties)
        {
            const auto& fields = property.Drawers[isCamera ? 1 : 0];
            kProperties[property.Id].Build(view, drawers, target, fields);
        }

        if (auto actor = target.Lock())
        {
            if (auto light = actor->GetComponent<DirectionalLightComponent>())
            {
                const WeakPtr<DirectionalLightComponent> weakLight(light);
                auto intensity = BindObjectValue<float>(
                    view, weakLight, &DirectionalLightComponent::GetIntensity,
                    [](DirectionalLightComponent& component, float value)
                    {
                        component.SetIntensity(std::max(0.0f, value));
                    });
                view.AddSection(String(u"Directional Light"));
                view.AddRow(String(u"Intensity"),
                {
                    PropertiesEditor::NumberField
                    {
                        .Label = String(),
                        .Binding = std::move(intensity),
                    },
                });
            }
        }
    }
}
