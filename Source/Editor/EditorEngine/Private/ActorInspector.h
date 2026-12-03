#pragma once

#include "PropertyDrawer.h"
#include <array>
#include <span>
#include <vector>
#include "ActorInspector.generated.h"

namespace libe
{
    class Actor;
    class EditHistory;
    template<class T> class WeakPtr;

    LIBECLASS()
    class InspectorDrawerLayout final : public Object
    {
        GENERATED_BODY()

    public:
        LIBEFUNCTION()
        void AddField(int field);
        std::span<const int> GetFields() const noexcept;

    private:
        std::vector<int> m_fields;
    };

    class ActorInspector
    {
    public:
        void AddProperty(int property);
        void SetDrawer(int property, int selectionKind, std::span<const int> fields);
        void Build(PropertiesEditor& view, const PropertyDrawerRegistry& drawers, const WeakPtr<Actor>& target,
            bool isCamera, EditHistory& history) const;

    private:
        struct Property
        {
            int Id;
            std::array<std::vector<int>, 2> Drawers;
        };

        std::vector<Property> m_properties;
    };
}
