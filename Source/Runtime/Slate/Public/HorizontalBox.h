#pragma once

#include "NativeGameApi.h"
#include "BoxPanel.h"
#include "HorizontalBox.generated.h"

namespace libe
{
    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class SLATE_API HorizontalBox final : public BoxPanel
    {
        GENERATED_BODY()

    public:
        HorizontalBox() noexcept
            : BoxPanel(true)
        {
        }
    };
    LIBE_END_HOST_API
}
