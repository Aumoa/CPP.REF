#pragma once

#include "SharedRef.h"
#include "StaticMeshAsset.h"

namespace libe::primitives
{
    // Each call returns an independent asset. All dimensions are one unit.
    SharedRef<StaticMeshAsset> CreateBox();
    SharedRef<StaticMeshAsset> CreateSphere();
    // Centered on the XZ plane, facing +Y.
    SharedRef<StaticMeshAsset> CreatePlane();
}
