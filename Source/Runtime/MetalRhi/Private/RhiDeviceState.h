#pragma once

#include "RhiDevice.h"
#import <Metal/Metal.h>

namespace libe
{
    struct RhiDevice::State
    {
        WindowSurface Surface;
        id<MTLDevice> Device = nil;
        id<MTLCommandQueue> GraphicsQueue = nil;

        ~State() noexcept
        {
            [GraphicsQueue release];
            [Device release];
        }
    };
}
