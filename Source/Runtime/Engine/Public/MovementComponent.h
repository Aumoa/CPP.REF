#pragma once

#include "NativeGameApi.h"
#include "Component.h"
#include "Vector.h"
#include "MovementComponent.generated.h"

namespace libe
{
    // Direct transform movement; collision and physics are not implemented.
    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class ENGINE_API MovementComponent : public Component
    {
        GENERATED_BODY()

    public:
        LIBEFUNCTION()
        void MoveWorld(const Vector3f& displacement);
    };
    LIBE_END_HOST_API
}
