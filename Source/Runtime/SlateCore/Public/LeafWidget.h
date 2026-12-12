#pragma once

#include "NativeGameApi.h"
#include "Widget.h"
#include "LeafWidget.generated.h"

namespace libe
{
    // A widget without children in the Slate tree.
    LIBECLASS()
    class LIBE_GAME_API LeafWidget : public Widget
    {
        GENERATED_BODY()
    };
}
