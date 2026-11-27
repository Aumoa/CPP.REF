#pragma once

#include "BoxPanel.h"
#include "VerticalBox.generated.h"

namespace libe
{
    LIBECLASS()
    class VerticalBox final : public BoxPanel
    {
        GENERATED_BODY()

    public:
        VerticalBox() noexcept
            : BoxPanel(false)
        {
        }
    };
}
