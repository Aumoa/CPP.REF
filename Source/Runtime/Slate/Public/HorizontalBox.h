#pragma once

#include "BoxPanel.h"
#include "HorizontalBox.generated.h"

namespace libe
{
    LIBECLASS()
    class HorizontalBox final : public BoxPanel
    {
        GENERATED_BODY()

    public:
        HorizontalBox() noexcept
            : BoxPanel(true)
        {
        }
    };
}
