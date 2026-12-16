#pragma once

#include "NativeGameApi.h"
#include "GridPanel.h"
#include "UniformGridPanel.generated.h"

namespace libe
{
    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class SLATE_API UniformGridPanel final : public GridPanel
    {
        GENERATED_BODY()

    public:
        UniformGridPanel() noexcept;
    };
    LIBE_END_HOST_API
}
