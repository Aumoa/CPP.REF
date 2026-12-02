#pragma once

#include "Component.h"
#include "PropertyDrawer.h"
#include "WeakPtr.h"
#include "NativeComponentInspector.generated.h"

namespace libe
{
    LIBECLASS()
    class NativeComponentInspector : public Object
    {
        GENERATED_BODY()

    public:
        virtual const Type* GetComponentType() const noexcept = 0;
        virtual void Build(PropertiesEditor& view, const PropertyDrawerRegistry& drawers,
            const WeakPtr<Component>& component) const = 0;

        static void DrawDefault(PropertiesEditor& view, const PropertyDrawerRegistry& drawers,
            const WeakPtr<Component>& component);
    };
}
