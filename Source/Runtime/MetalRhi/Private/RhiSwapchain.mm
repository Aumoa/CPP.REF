#include "RhiSwapchain.h"
#include "RhiDeviceState.h"
#include "RhiPipelineState.h"
#include "RhiTextureState.h"

#import <Cocoa/Cocoa.h>
#import <QuartzCore/CAMetalLayer.h>
#include <stdexcept>
#include <algorithm>
#include <utility>

namespace libe
{
    struct RhiSwapchain::State
    {
        std::shared_ptr<RhiDevice::State> Device;
        NSView* View = nil; // Borrowed; the window must outlive the swapchain.
        CAMetalLayer* Layer = nil;
        id<MTLTexture> Depth = nil;
        CALayer* PreviousLayer = nil;
        bool PreviouslyWantedLayer = false;

        ~State() noexcept
        {
            if (View != nil && [View layer] == Layer)
            {
                [View setLayer:PreviousLayer];
                [View setWantsLayer:PreviouslyWantedLayer];
            }

            [PreviousLayer release];
            [Depth release];
            [Layer release];
        }
    };

    RhiSwapchain::RhiSwapchain() noexcept = default;
    RhiSwapchain::~RhiSwapchain() noexcept = default;

    void RhiSwapchain::Initialize(RhiDevice& device)
    {
        if (![NSThread isMainThread])
        {
            throw std::logic_error("Metal window presentation requires the main thread.");
        }

        if (m_state || !device.IsInitialized() || device.m_state->Surface.System != WindowSystem::Cocoa)
        {
            throw std::logic_error("A fresh swapchain and a window-backed device are required.");
        }

        @autoreleasepool
        {
            auto* view = reinterpret_cast<NSView*>(device.m_state->Surface.WindowHandle);
            if ([view window] == nil || [[view layer] isKindOfClass:[CAMetalLayer class]])
            {
                throw std::logic_error("Metal requires an attached view without an existing Metal layer.");
            }

            auto state = std::make_unique<State>();
            state->Device = device.m_state;
            state->PreviousLayer = [[view layer] retain];
            state->PreviouslyWantedLayer = [view wantsLayer];
            state->Layer = [[CAMetalLayer alloc] init];
            if (state->Layer == nil)
            {
                throw std::runtime_error("Cannot create CAMetalLayer.");
            }

            auto* layer = state->Layer;
            layer.device = state->Device->Device;
            layer.pixelFormat = MTLPixelFormatBGRA8Unorm_sRGB;
            CGColorSpaceRef colorSpace = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
            if (colorSpace == nullptr)
            {
                throw std::runtime_error("Cannot create the Metal presentation sRGB color space.");
            }
            layer.colorspace = colorSpace;
            CGColorSpaceRelease(colorSpace);
            layer.framebufferOnly = YES;
            layer.maximumDrawableCount = 2;
            layer.allowsNextDrawableTimeout = YES;
            layer.displaySyncEnabled = NO;
            layer.opaque = YES;
            layer.frame = [view bounds];
            layer.autoresizingMask = kCALayerWidthSizable | kCALayerHeightSizable;
            layer.contentsScale = [[view window] backingScaleFactor];
            const NSSize extent = [view convertSizeToBacking:[view bounds].size];
            if (extent.width > 0 && extent.height > 0)
            {
                layer.drawableSize = extent;
            }

            state->View = view;
            [view setLayer:layer];
            [view setWantsLayer:YES];
            m_deviceIdentity = device.m_state.get();
            m_state = std::move(state);
        }
    }

    void RhiSwapchain::PresentNative(uint32_t width, uint32_t height,
        const std::array<float, 4>& color, std::span<const RhiDrawCommand> commands)
    {
        check(m_state);
        if (![NSThread isMainThread])
        {
            throw std::logic_error("Metal presentation requires the main thread.");
        }

        auto& state = *m_state;
        if ([state.View layer] != state.Layer)
        {
            throw std::logic_error("The view no longer owns this swapchain's Metal layer.");
        }

        NSWindow* window = [state.View window];
        if (window == nil)
        {
            throw std::logic_error("The Metal presentation view is no longer attached to a window.");
        }

        if (![window isVisible] ||
            [window isMiniaturized] || [state.View isHiddenOrHasHiddenAncestor])
        {
            return;
        }

        @autoreleasepool
        {
            state.Layer.contentsScale = [window backingScaleFactor];
            state.Layer.frame = [state.View bounds];
            const CGSize extent = CGSizeMake(width, height);
            if (!CGSizeEqualToSize(state.Layer.drawableSize, extent))
            {
                state.Layer.drawableSize = extent;
            }

            id<CAMetalDrawable> drawable = [state.Layer nextDrawable];
            if (drawable == nil)
            {
                throw std::runtime_error("CAMetalLayer nextDrawable timed out or could not allocate a drawable.");
            }

            if (state.Depth == nil || state.Depth.width != drawable.texture.width ||
                state.Depth.height != drawable.texture.height)
            {
                MTLTextureDescriptor* desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float
                    width:drawable.texture.width height:drawable.texture.height mipmapped:NO];
                desc.usage = MTLTextureUsageRenderTarget;
                desc.storageMode = MTLStorageModePrivate;
                id<MTLTexture> depth = [state.Device->Device newTextureWithDescriptor:desc];
                if (depth == nil)
                {
                    throw std::runtime_error("Cannot allocate Metal depth texture.");
                }
                [state.Depth release];
                state.Depth = depth;
            }

            id<MTLCommandBuffer> buffer = [state.Device->GraphicsQueue commandBuffer];
            if (buffer == nil)
            {
                throw std::runtime_error("Metal commandBuffer allocation failed.");
            }

            MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
            pass.colorAttachments[0].texture = drawable.texture;
            pass.colorAttachments[0].loadAction = MTLLoadActionClear;
            pass.colorAttachments[0].storeAction = MTLStoreActionStore;
            pass.colorAttachments[0].clearColor = MTLClearColorMake(color[0], color[1], color[2], color[3]);
            pass.depthAttachment.texture = state.Depth;
            pass.depthAttachment.loadAction = MTLLoadActionClear;
            pass.depthAttachment.storeAction = MTLStoreActionDontCare;
            pass.depthAttachment.clearDepth = 1.0;
            id<MTLRenderCommandEncoder> encoder = [buffer renderCommandEncoderWithDescriptor:pass];
            if (encoder == nil)
            {
                throw std::runtime_error("Metal render command encoder allocation failed.");
            }

            [encoder setCullMode:MTLCullModeNone];
            for (const auto& draw : commands)
            {
                auto& pipeline = *draw.Pipeline->m_state;
                const MTLViewport viewport
                {
                    .originX = static_cast<double>(draw.Viewport.X),
                    .originY = static_cast<double>(draw.Viewport.Y),
                    .width = static_cast<double>(draw.Viewport.Width),
                    .height = static_cast<double>(draw.Viewport.Height),
                    .znear = 0,
                    .zfar = 1,
                };
                const MTLScissorRect scissor
                {
                    .x = draw.Viewport.X,
                    .y = draw.Viewport.Y,
                    .width = draw.Viewport.Width,
                    .height = draw.Viewport.Height,
                };
                std::array<float, 16> constants
                {
                };
                std::copy_n(draw.Constants.begin(), draw.ConstantCount, constants.begin());
                [encoder setRenderPipelineState:pipeline.Pipeline];
                [encoder setDepthStencilState:pipeline.DepthState];
                [encoder setViewport:viewport];
                [encoder setScissorRect:scissor];
                [encoder setVertexBuffer:pipeline.VertexBuffer offset:0 atIndex:0];
                [encoder setVertexBytes:constants.data() length:sizeof(constants) atIndex:1];
                [encoder setFragmentTexture:draw.Texture ? draw.Texture->m_state->Texture : nil atIndex:0];
                [encoder setFragmentSamplerState:draw.Texture ? draw.Texture->m_state->Sampler : nil atIndex:0];
                [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:draw.FirstVertex vertexCount:draw.VertexCount];
            }

            [encoder endEncoding];
            [buffer presentDrawable:drawable];
            [buffer commit];
            // Keep GPU completion for synchronous texture updates and resource lifetime, not display pacing.
            // No submitted commands survive Present or teardown in this bootstrap.
            [buffer waitUntilCompleted];
            if (buffer.status != MTLCommandBufferStatusCompleted)
            {
                const char* diagnostic = [[buffer.error localizedDescription] UTF8String];
                throw std::runtime_error(std::string("Metal presentation command failed: ") +
                    (diagnostic != nullptr ? diagnostic : "unknown command buffer error"));
            }
        }
    }

    void RhiSwapchain::Shutdown() noexcept
    {
        m_commands.clear();
        m_state.reset();
        m_deviceIdentity = nullptr;
        m_recording = false;
    }
}
