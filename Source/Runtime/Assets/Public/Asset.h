#pragma once

#include "Object.h"
#include "ReflectionMacros.h"
#include "Asset.generated.h"

namespace libe
{
    LIBECLASS()
    class Asset : public Object
    {
        GENERATED_BODY()

    protected:
        Asset() noexcept = default;
    };
}
