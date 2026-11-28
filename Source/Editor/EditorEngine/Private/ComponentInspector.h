#pragma once

#include "PropertyDrawer.h"
#include "WeakPtr.h"

namespace libe
{
    class Actor;
    class Component;
    class Type;

    class ComponentInspector
    {
    public:
        using ComponentEditor = void (*)(PropertiesEditor&, const PropertyDrawerRegistry&, const WeakPtr<Component>&);

        ComponentInspector();
        void Build(PropertiesEditor& view, const PropertyDrawerRegistry& drawers, Actor& actor) const;

    private:
        struct Entry
        {
            ComponentEditor DefaultEditor;
            ComponentEditor CustomEditor = nullptr;
        };

        std::unordered_map<const Type*, Entry> m_editors;
    };
}
