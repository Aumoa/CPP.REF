#include "RhiSwapchain.h"
#include "RhiOffscreenTarget.h"
#include "RhiDeviceState.h"
#include "RhiPipelineState.h"
#include "RhiTextureState.h"

#import <Cocoa/Cocoa.h>
#import <QuartzCore/CAMetalLayer.h>
#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>

namespace libe
{
    struct MetalFrameEncoder
    {
        static id<MTLTexture> CreateDepth(id<MTLDevice> device, NSUInteger width, NSUInteger height, bool sampleable = false)
        {
            MTLTextureDescriptor* desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float
                width:width height:height mipmapped:NO];
            desc.usage = sampleable ? MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead : MTLTextureUsageRenderTarget;
            desc.storageMode = MTLStorageModePrivate;
            id<MTLTexture> depth = [device newTextureWithDescriptor:desc];
            if (depth == nil)
            {
                throw std::runtime_error("Cannot allocate Metal depth texture.");
            }
            return depth;
        }

        static id<MTLCommandBuffer> Encode(id<MTLCommandQueue> queue, id<MTLTexture> target, id<MTLTexture> depth,
            const std::array<float, 4>& color, std::span<const RhiDrawCommand> commands,
            const RhiDepthMapPass& depthMap, id<MTLTexture>& depthMapTexture)
        {
            id<MTLCommandBuffer> buffer = [queue commandBuffer];
            if (buffer == nil)
            {
                throw std::runtime_error("Metal commandBuffer allocation failed.");
            }

            if (depthMap.IsEnabled())
            {
                if (depthMapTexture == nil)
                {
                    constexpr auto size = RhiDepthMapPass::kResolution;
                    depthMapTexture = CreateDepth(queue.device, size, size, true);
                }

                MTLRenderPassDescriptor* shadowPass = [MTLRenderPassDescriptor renderPassDescriptor];
                shadowPass.depthAttachment.texture = depthMapTexture;
                shadowPass.depthAttachment.loadAction = MTLLoadActionClear;
                shadowPass.depthAttachment.storeAction = MTLStoreActionStore;
                shadowPass.depthAttachment.clearDepth = 1.0;
                EncodeDraws(buffer, shadowPass, depthMap.Commands, depthMap, depthMapTexture);
            }

            MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
            pass.colorAttachments[0].texture = target;
            pass.colorAttachments[0].loadAction = MTLLoadActionClear;
            pass.colorAttachments[0].storeAction = MTLStoreActionStore;
            pass.colorAttachments[0].clearColor = MTLClearColorMake(color[0], color[1], color[2], color[3]);
            pass.depthAttachment.texture = depth;
            pass.depthAttachment.loadAction = MTLLoadActionClear;
            pass.depthAttachment.storeAction = MTLStoreActionDontCare;
            pass.depthAttachment.clearDepth = 1.0;
            EncodeDraws(buffer, pass, commands, depthMap, depthMapTexture);
            return buffer;
        }

        static void EncodeDraws(id<MTLCommandBuffer> buffer, MTLRenderPassDescriptor* pass,
            std::span<const RhiDrawCommand> commands, const RhiDepthMapPass& depthMap, id<MTLTexture> depthMapTexture)
        {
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
                [encoder setRenderPipelineState:pipeline.Pipeline];
                [encoder setDepthStencilState:pipeline.DepthState];
                [encoder setViewport:viewport];
                [encoder setScissorRect:scissor];
                [encoder setVertexBuffer:pipeline.VertexBuffer offset:0 atIndex:0];
                [encoder setVertexBytes:draw.Constants.data() length:sizeof(draw.Constants) atIndex:1];
                if (!draw.Pipeline->m_depthOnly)
                {
                    [encoder setFragmentBytes:draw.Constants.data() length:sizeof(draw.Constants) atIndex:1];
                    if (draw.Pipeline->m_samplesDepthMap)
                    {
                        const auto& transform = depthMap.SampleTransforms[draw.DepthMapTransformIndex];
                        [encoder setVertexBytes:transform.data() length:sizeof(transform) atIndex:2];
                        [encoder setFragmentTexture:depthMapTexture atIndex:0];
                    }
                    else if (draw.Texture)
                    {
                        [encoder setFragmentTexture:draw.Texture->m_state->Texture atIndex:0];
                        [encoder setFragmentSamplerState:draw.Texture->m_state->Sampler atIndex:0];
                    }
                }
                [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:draw.FirstVertex vertexCount:draw.VertexCount];
            }

            [encoder endEncoding];
        }

        static void Complete(id<MTLCommandBuffer> buffer)
        {
            [buffer commit];
            // Keep GPU completion for synchronous texture updates and resource lifetime, not display pacing.
            // No submitted commands survive Present or teardown in this bootstrap.
            [buffer waitUntilCompleted];
            if (buffer.status != MTLCommandBufferStatusCompleted)
            {
                const char* diagnostic = [[buffer.error localizedDescription] UTF8String];
                throw std::runtime_error(std::string("Metal frame submission failed: ") +
                    (diagnostic != nullptr ? diagnostic : "unknown command buffer error"));
            }
        }
    };

    struct RhiSwapchain::State
    {
        std::shared_ptr<RhiDevice::State> Device;
        NSView* View = nil; // Borrowed; the window must outlive the swapchain.
        CAMetalLayer* Layer = nil;
        id<MTLTexture> Depth = nil;
        id<MTLTexture> DepthMap = nil;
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
            [DepthMap release];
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
        const std::array<float, 4>& color, std::span<const RhiDrawCommand> commands,
        const RhiDepthMapPass& depthMap)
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
                const auto depth = MetalFrameEncoder::CreateDepth(state.Device->Device,
                    drawable.texture.width, drawable.texture.height);
                [state.Depth release];
                state.Depth = depth;
            }

            auto buffer = MetalFrameEncoder::Encode(state.Device->GraphicsQueue, drawable.texture,
                state.Depth, color, commands, depthMap, state.DepthMap);
            [buffer presentDrawable:drawable];
            MetalFrameEncoder::Complete(buffer);
        }
    }

    void RhiSwapchain::Shutdown() noexcept
    {
        CancelFrame();
        m_state.reset();
        m_deviceIdentity = nullptr;
        m_recording = false;
    }

    struct RhiOffscreenTarget::State
    {
        std::shared_ptr<RhiDevice::State> Device;
        id<MTLTexture> Color = nil;
        id<MTLTexture> Depth = nil;
        id<MTLTexture> DepthMap = nil;
        id<MTLBuffer> Readback = nil;
        NSUInteger RowPitch = 0;

        ~State() noexcept
        {
            [Readback release];
            [DepthMap release];
            [Depth release];
            [Color release];
        }

        void Allocate(uint32_t width, uint32_t height)
        {
            MTLTextureDescriptor* desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm_sRGB
                width:width height:height mipmapped:NO];
            desc.usage = MTLTextureUsageRenderTarget;
            desc.storageMode = MTLStorageModePrivate;
            Color = [Device->Device newTextureWithDescriptor:desc];
            if (Color == nil)
            {
                throw std::runtime_error("Cannot allocate Metal offscreen color texture.");
            }

            Depth = MetalFrameEncoder::CreateDepth(Device->Device, width, height);
            constexpr NSUInteger kReadbackAlignment = 256;
            const auto rowSize = static_cast<NSUInteger>(width) * 4;
            RowPitch = (rowSize + kReadbackAlignment - 1) & ~(kReadbackAlignment - 1);
            Readback = [Device->Device newBufferWithLength:RowPitch * height options:MTLResourceStorageModeShared];
            if (Readback == nil)
            {
                throw std::runtime_error("Cannot allocate Metal offscreen readback buffer.");
            }
        }

        std::vector<uint8_t> Read(const std::array<float, 4>& color, std::span<const RhiDrawCommand> commands,
            const RhiDepthMapPass& depthMap)
        {
            const auto width = Color.width;
            const auto height = Color.height;
            auto buffer = MetalFrameEncoder::Encode(Device->GraphicsQueue, Color, Depth, color, commands, depthMap, DepthMap);
            id<MTLBlitCommandEncoder> blit = [buffer blitCommandEncoder];
            if (blit == nil)
            {
                throw std::runtime_error("Cannot allocate Metal readback encoder.");
            }

            [blit copyFromTexture:Color sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
                sourceSize:MTLSizeMake(width, height, 1) toBuffer:Readback destinationOffset:0
                destinationBytesPerRow:RowPitch destinationBytesPerImage:RowPitch * height];
            [blit endEncoding];
            MetalFrameEncoder::Complete(buffer);

            const auto* source = static_cast<const uint8_t*>([Readback contents]);
            std::vector<uint8_t> pixels(width * height * 4);
            for (NSUInteger y = 0; y < height; ++y)
            {
                for (NSUInteger x = 0; x < width; ++x)
                {
                    const auto* bgra = source + y * RowPitch + x * 4;
                    auto* rgba = pixels.data() + (y * width + x) * 4;
                    rgba[0] = bgra[2];
                    rgba[1] = bgra[1];
                    rgba[2] = bgra[0];
                    rgba[3] = bgra[3];
                }
            }
            return pixels;
        }
    };

    RhiOffscreenTarget::RhiOffscreenTarget() noexcept = default;
    RhiOffscreenTarget::~RhiOffscreenTarget() noexcept = default;

    void RhiOffscreenTarget::Initialize(RhiDevice& device)
    {
        if (m_state || !device.IsInitialized() || device.m_state->Surface.System != WindowSystem::Unknown)
        {
            throw std::logic_error("A fresh offscreen target and a headless device are required.");
        }

        auto state = std::make_unique<State>();
        state->Device = device.m_state;
        m_deviceIdentity = device.m_state.get();
        m_state = std::move(state);
    }

    std::vector<uint8_t> RhiOffscreenTarget::ReadPixels()
    {
        EndRecording();
        try
        {
            @autoreleasepool
            {
                if (m_state->Color.width != m_width || m_state->Color.height != m_height)
                {
                    auto resized = std::make_unique<State>();
                    resized->Device = m_state->Device;
                    resized->Allocate(m_width, m_height);
                    m_state = std::move(resized);
                }

                auto pixels = m_state->Read(m_clearColor, m_commands, m_depthMap);
                CancelFrame();
                return pixels;
            }
        }
        catch (...)
        {
            CancelFrame();
            throw;
        }
    }

    void RhiOffscreenTarget::Shutdown() noexcept
    {
        CancelFrame();
        m_state.reset();
        m_deviceIdentity = nullptr;
    }
}
