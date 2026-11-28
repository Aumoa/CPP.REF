#include "PropertyDrawer.h"
#include "PropertiesEditor.h"
#include "Type.h"
#include <stdexcept>

namespace libe
{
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

        const auto drawer = m_drawers.find(property.GetValueType());
        if (drawer == m_drawers.end())
        {
            throw std::logic_error("No property drawer was registered for the selected value type.");
        }

        drawer->second->Build(view, property);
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
        auto read = [number]
        {
            return number.Read().value_or(0.0f);
        };
        view.Observe([read, previous = read()]() mutable
        {
            const auto value = read();
            return std::exchange(previous, value) != value;
        });
        view.AddRow(property.Label,
        {
            PropertiesEditor::NumberField
            {
                .Label = String(),
                .Binding = PropertiesEditor::NumberBinding<float>
                {
                    .Read = read,
                    .Write = [number](float value)
                    {
                        number.Write(value);
                    },
                },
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
