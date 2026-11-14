#pragma once

#include <WindowDesc.h>

namespace libe
{
    // Each executable product supplies exactly one implementation of this configuration hook.
    // Launch calls the product through this contract without depending on its module.
    WindowDesc GetApplicationWindowDesc();

    // Native entry points call this common startup/engine-loop/exception boundary.
    int LaunchApplication() noexcept;
}
