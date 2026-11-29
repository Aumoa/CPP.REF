#pragma once

#include "Component.h"
#include "SharedPtr.h"
#include "StaticMesh.h"
#include "StaticMeshComponent.generated.h"

namespace libe
{
    LIBECLASS()
    class StaticMeshComponent final : public Component
    {
        GENERATED_BODY()

    public:
        LIBEFUNCTION(Property)
        SharedPtr<StaticMesh> GetMesh() const noexcept;

        LIBEFUNCTION(Property)
        void SetMesh(const SharedPtr<StaticMesh>& mesh) noexcept;

    private:
        SharedPtr<StaticMesh> m_mesh;
    };
}
