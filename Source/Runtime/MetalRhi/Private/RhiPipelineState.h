#pragma once

#include "RhiPipeline.h"
#include "RhiDeviceState.h"

namespace libe
{
    struct RhiPipeline::State
    {
        std::shared_ptr<RhiDevice::State> Device;
        id<MTLRenderPipelineState> Pipeline = nil;
        id<MTLDepthStencilState> DepthState = nil;
        id<MTLBuffer> VertexBuffer = nil;

        ~State() noexcept
        {
            // Present waits for completion; recorded draws retain their pipeline until then.
            [VertexBuffer release];
            [DepthState release];
            [Pipeline release];
        }
    };
}
