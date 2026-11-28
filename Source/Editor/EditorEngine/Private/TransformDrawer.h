#pragma once

#include "PropertyDrawer.h"
#include "Transform.h"
#include <span>
#include "TransformDrawer.generated.h"

namespace libe
{
    LIBECLASS()
    class TransformDrawer final : public PropertyDrawer
    {
        GENERATED_BODY()

    public:
        virtual std::type_index GetValueType() const noexcept override;
        virtual void Build(PropertiesEditor& view, const PropertyHandle& property) const override;
        static bool SupportsField(int field) noexcept;
        static void BuildFields(PropertiesEditor& view, const TypedPropertyHandle<Transformf>& transform,
            std::span<const int> fields);
    };
}
