#pragma once

#include "Component.h"
#include "SharedPtr.h"
#include "StaticMeshAsset.h"
#include "StaticMeshComponent.generated.h"

namespace libe
{
    LIBECLASS()
    class StaticMeshComponent final : public Component
    {
        GENERATED_BODY()

    public:
        LIBEFUNCTION(Property)
        SharedPtr<StaticMeshAsset> GetMesh() const noexcept;

        LIBEFUNCTION(Property)
        void SetMesh(const SharedPtr<StaticMeshAsset>& mesh) noexcept;

    private:
        SharedPtr<StaticMeshAsset> m_mesh;
    };
}
