#include "PropertyDrawer.h"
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

    void PropertyDrawerRegistry::Build(PropertiesEditor& view, const PropertyHandle& property) const
    {
        const auto drawer = m_drawers.find(property.GetValueType());
        if (drawer == m_drawers.end())
        {
            throw std::logic_error("No property drawer was registered for the selected value type.");
        }

        drawer->second->Build(view, property);
    }
}
