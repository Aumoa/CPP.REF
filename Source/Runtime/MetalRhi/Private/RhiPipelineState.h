#pragma once

#include "RhiPipeline.h"
#include "RhiDeviceState.h"

namespace libe
{
    struct RhiPipeline::State
    {
        std::shared_ptr<RhiDevice::State> Device;
        id<MTLRenderPipelineState> Pipeline = nil;
        id<MTLComputePipelineState> RayPipeline = nil;
        id<MTLDepthStencilState> DepthState = nil;
        id<MTLSamplerState> TextureSampler = nil;
        id<MTLBuffer> VertexBuffer = nil;
        id<MTLAccelerationStructure> RayGeometry = nil;
        id<MTLBuffer> RayRefitScratch = nil;
        bool RayGeometryDirty = false;

        ~State() noexcept
        {
            // Present waits for completion; recorded draws retain their pipeline until then.
            [RayGeometry release];
            [RayRefitScratch release];
            [VertexBuffer release];
            [TextureSampler release];
            [DepthState release];
            [Pipeline release];
            [RayPipeline release];
        }
    };
}
