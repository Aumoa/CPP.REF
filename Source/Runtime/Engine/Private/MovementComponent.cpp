#include "MovementComponent.h"
#include "Actor.h"

#include <stdexcept>

namespace libe
{
    void MovementComponent::MoveWorld(const Vector3f& displacement)
    {
        auto* owner = GetOwner();
        if (owner == nullptr || !owner->IsComponentAlive(GetHandle()))
        {
            throw std::logic_error("A live attached MovementComponent is required to move.");
        }

        owner->GetTransform().Position += displacement;
    }
}
