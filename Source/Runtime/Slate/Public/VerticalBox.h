#pragma once

#include "BoxPanel.h"
#include "NativeGameApi.h"
#include "VerticalBox.generated.h"

namespace libe
{
    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class SLATE_API VerticalBox final : public BoxPanel
    {
        GENERATED_BODY()

    public:
        VerticalBox() noexcept
            : BoxPanel(false)
        {
        }
    };
    LIBE_END_HOST_API
}
