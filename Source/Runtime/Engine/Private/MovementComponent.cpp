#include "MovementComponent.h"
#include "Actor.h"

#include <stdexcept>

namespace libe
{
    void MovementComponent::MoveWorld(const Vector3f& displacement)
    {
        if (!IsAttached())
        {
            throw std::logic_error("A live attached MovementComponent is required to move.");
        }

        GetOwner()->TranslateWorld(displacement);
    }
}
