#pragma once

#include "RhiTexture.h"
#include "RhiDeviceState.h"

namespace libe
{
    struct RhiTexture::State
    {
        std::shared_ptr<RhiDevice::State> Device;
        id<MTLTexture> Texture = nil;
        id<MTLSamplerState> Sampler = nil;
        uint32_t PixelBytes = 4;

        ~State() noexcept
        {
            // Present completes submitted work before releasing its retained draws.
            [Sampler release];
            [Texture release];
        }
    };
}
