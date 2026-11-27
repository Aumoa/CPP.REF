#pragma once

#include "Component.h"
#include "Vector.h"
#include "MovementComponent.generated.h"

namespace libe
{
    // Direct transform movement; collision and physics are not implemented.
    LIBECLASS()
    class MovementComponent : public Component
    {
        GENERATED_BODY()

    public:
        LIBEFUNCTION()
        void MoveWorld(const Vector3f& displacement);
    };
}
