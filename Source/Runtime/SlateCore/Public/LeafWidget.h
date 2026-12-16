#pragma once

#include "NativeGameApi.h"
#include "Widget.h"
#include "LeafWidget.generated.h"

namespace libe
{
    // A widget without children in the Slate tree.
    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class SLATECORE_API LeafWidget : public Widget
    {
        GENERATED_BODY()
    };
    LIBE_END_HOST_API
}
