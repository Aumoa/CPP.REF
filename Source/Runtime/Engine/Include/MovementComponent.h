#pragma once

#include <Component.h>
#include <Vector.h>

namespace libe
{
    // Direct transform movement; collision and physics are not implemented.
    class MovementComponent : public Component
    {
    public:
        void MoveWorld(const Vector3F& displacement);
    };
}
