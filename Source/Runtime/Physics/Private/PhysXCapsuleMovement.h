#pragma once

#include "PhysicsQueries.h"

namespace physx
{
    class PxScene;
    struct PxQueryFilterData;
    class PxQueryFilterCallback;
}

namespace libe::physics
{
    GroundedCharacterMoveResult SweepCapsule(physx::PxScene* scene, const CapsuleMove& move,
        const physx::PxQueryFilterData& filterData, physx::PxQueryFilterCallback& filter,
        float maxRecoveryDistance, bool reportSupport);
}
