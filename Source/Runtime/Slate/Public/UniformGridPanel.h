#pragma once

#include "GridPanel.h"
#include "UniformGridPanel.generated.h"

namespace libe
{
    LIBECLASS()
    class UniformGridPanel final : public GridPanel
    {
        GENERATED_BODY()

    public:
        UniformGridPanel() noexcept;
    };
}
