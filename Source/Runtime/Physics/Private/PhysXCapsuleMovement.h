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
    CapsuleMoveResult SweepCapsule(physx::PxScene* scene, const CapsuleMove& move,
        const physx::PxQueryFilterData& filterData, physx::PxQueryFilterCallback& filter);
}
