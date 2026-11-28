#pragma once

#include "Asset.h"
#include "MeshAsset.generated.h"

namespace libe
{
    LIBECLASS()
    class MeshAsset : public Asset
    {
        GENERATED_BODY()

    protected:
        MeshAsset() noexcept = default;
    };
}
