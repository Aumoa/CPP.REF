#pragma once

#include "BoxPanel.h"
#include "NativeGameApi.h"
#include "VerticalBox.generated.h"

namespace libe
{
    LIBECLASS()
    class LIBE_GAME_API VerticalBox final : public BoxPanel
    {
        GENERATED_BODY()

    public:
        VerticalBox() noexcept
            : BoxPanel(false)
        {
        }
    };
}
