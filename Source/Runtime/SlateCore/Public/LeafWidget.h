#pragma once

#include "Widget.h"
#include "LeafWidget.generated.h"

namespace libe
{
    // A widget without children in the Slate tree.
    LIBECLASS()
    class LeafWidget : public Widget
    {
        GENERATED_BODY()
    };
}
