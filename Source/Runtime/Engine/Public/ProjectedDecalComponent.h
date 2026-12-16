#pragma once

#include "Component.h"
#include "NativeGameApi.h"
#include "ProjectedDecalMaterial.h"
#include "StaticMeshComponent.h"
#include "Transform.h"
#include <optional>
#include "ProjectedDecalComponent.generated.h"

namespace libe
{
    // Runtime color projection on an explicitly selected static mesh component.
    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class ENGINE_API ProjectedDecalComponent final : public Component
    {
        GENERATED_BODY()

    public:
        void SetReceiver(const SharedPtr<StaticMeshComponent>& receiver) noexcept;
        void SetMaterial(ProjectedDecalMaterial material) noexcept;
        // World-space center and rotation; positive Scale holds the box half-extents.
        // Returns false and preserves the previous projection if the volume is invalid.
        bool SetProjection(const Transformf& worldBox) noexcept;
        void SetEnabled(bool enabled) noexcept;

        SharedPtr<const StaticMeshComponent> GetReceiver() const noexcept;
        const ProjectedDecalMaterial& GetMaterial() const noexcept;
        const std::optional<Matrix4x4f>& GetWorldToProjector() const noexcept;
        bool IsEnabled() const noexcept;

    private:
        WeakPtr<const StaticMeshComponent> m_receiver;
        ProjectedDecalMaterial m_material;
        std::optional<Matrix4x4f> m_worldToProjector;
        bool m_isEnabled = true;
    };
    LIBE_END_HOST_API
}
