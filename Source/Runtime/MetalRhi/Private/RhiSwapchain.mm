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
#include <unordered_map>

namespace libe
{
    struct MetalRayScene
    {
        id<MTLAccelerationStructure> Acceleration = nil;
        id<MTLBuffer> Surfaces = nil;
        NSArray<id<MTLAccelerationStructure>>* Meshes = nil;
        std::vector<RhiRayInstance> Instances;

        ~MetalRayScene() noexcept
        {
            [Acceleration release];
            [Surfaces release];
            [Meshes release];
        }
    };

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

        using PendingMeshes = std::unordered_map<RhiPipeline::State*, id<MTLAccelerationStructure>>;

        static id<MTLAccelerationStructure> BuildAcceleration(id<MTLCommandBuffer> buffer,
            id<MTLAccelerationStructureCommandEncoder> encoder, MTLAccelerationStructureDescriptor* desc)
        {
            if (encoder == nil)
            {
                throw std::runtime_error("Cannot create Metal acceleration structure encoder.");
            }
            const auto device = buffer.device;
            const auto sizes = [device accelerationStructureSizesWithDescriptor:desc];
            auto structure = [[device newAccelerationStructureWithSize:sizes.accelerationStructureSize] autorelease];
            auto scratch = [[device newBufferWithLength:sizes.buildScratchBufferSize
                options:MTLResourceStorageModePrivate] autorelease];
            if (structure == nil || scratch == nil)
            {
                throw std::runtime_error("Cannot allocate Metal acceleration structure.");
            }
            [encoder buildAccelerationStructure:structure descriptor:desc scratchBuffer:scratch scratchBufferOffset:0];
            return structure;
        }

        static std::shared_ptr<MetalRayScene> EncodeRayScene(id<MTLCommandBuffer> buffer,
            std::span<const RhiRayInstance> instances, const std::shared_ptr<MetalRayScene>& cache,
            PendingMeshes& pending)
        {
            if (instances.empty())
            {
                return nullptr;
            }
            if (cache && std::ranges::equal(cache->Instances, instances))
            {
                return cache;
            }

            auto meshes = [NSMutableArray<id<MTLAccelerationStructure>> array];
            std::vector<MTLAccelerationStructureInstanceDescriptor> nativeInstances;
            nativeInstances.reserve(instances.size());
            id<MTLAccelerationStructureCommandEncoder> encoder = nil;
            for (auto& source : instances)
            {
                auto& mesh = *source.Geometry->m_state;
                auto acceleration = mesh.RayGeometry;
                if (acceleration == nil)
                {
                    auto& built = pending[&mesh];
                    if (built == nil)
                    {
                        if (encoder == nil)
                        {
                            encoder = [buffer accelerationStructureCommandEncoder];
                        }
                        auto geometry = [MTLAccelerationStructureTriangleGeometryDescriptor descriptor];
                        geometry.vertexBuffer = mesh.VertexBuffer;
                        geometry.vertexStride = sizeof(RhiVertex);
                        geometry.triangleCount = source.Geometry->m_vertexCount / 3u;
                        geometry.opaque = YES;
                        auto primitive = [MTLPrimitiveAccelerationStructureDescriptor descriptor];
                        primitive.geometryDescriptors = @[geometry];
                        built = BuildAcceleration(buffer, encoder, primitive);
                    }
                    acceleration = built;
                }
                auto index = [meshes indexOfObjectIdenticalTo:acceleration];
                if (index == NSNotFound)
                {
                    index = meshes.count;
                    [meshes addObject:acceleration];
                }
                const auto& m = source.Transform;
                nativeInstances.push_back(MTLAccelerationStructureInstanceDescriptor
                {
                    .transformationMatrix = MTLPackedFloat4x3(
                        MTLPackedFloat3Make(m[0], m[4], m[8]),
                        MTLPackedFloat3Make(m[1], m[5], m[9]),
                        MTLPackedFloat3Make(m[2], m[6], m[10]),
                        MTLPackedFloat3Make(m[3], m[7], m[11])),
                    .options = MTLAccelerationStructureInstanceOptionOpaque,
                    .mask = 0xff,
                    .accelerationStructureIndex = static_cast<uint32_t>(index),
                });
            }
            [encoder endEncoding];

            auto upload = [[buffer.device newBufferWithBytes:nativeInstances.data()
                length:nativeInstances.size() * sizeof(nativeInstances.front()) options:MTLResourceStorageModeShared] autorelease];
            if (upload == nil)
            {
                throw std::runtime_error("Cannot allocate Metal ray instance buffer.");
            }
            auto top = [MTLInstanceAccelerationStructureDescriptor descriptor];
            top.instancedAccelerationStructures = meshes;
            top.instanceCount = nativeInstances.size();
            top.instanceDescriptorBuffer = upload;
            encoder = [buffer accelerationStructureCommandEncoder];
            auto result = std::make_shared<MetalRayScene>();
            const auto surfaces = BuildRaySurfaceTable(instances);
            result->Surfaces = [buffer.device newBufferWithBytes:surfaces.data()
                length:surfaces.size() * sizeof(RhiRaySurfaceRow) options:MTLResourceStorageModeShared];
            if (result->Surfaces == nil)
            {
                [encoder endEncoding];
                throw std::runtime_error("Cannot allocate Metal ray surface table.");
            }
            result->Acceleration = [BuildAcceleration(buffer, encoder, top) retain];
            [encoder endEncoding];
            result->Meshes = [meshes copy];
            result->Instances.assign(instances.begin(), instances.end());
            return result;
        }

        static void EnsureSampledColor(id<MTLDevice> device, id<MTLTexture>& texture, MTLPixelFormat format,
            NSUInteger width, NSUInteger height)
        {
            if (texture != nil && texture.width == width && texture.height == height)
            {
                return;
            }

            MTLTextureDescriptor* desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:
                format width:width height:height mipmapped:NO];
            desc.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
            desc.storageMode = MTLStorageModePrivate;
            auto replacement = [device newTextureWithDescriptor:desc];
            if (replacement == nil)
            {
                throw std::runtime_error("Cannot allocate Metal sampled color attachment.");
            }
            [texture release];
            texture = replacement;
        }

        static id<MTLCommandBuffer> Encode(id<MTLCommandQueue> queue, id<MTLTexture> target, id<MTLTexture> depth,
            const std::array<float, 4>& color, std::span<const RhiDrawCommand> commands,
            const RhiScenePasses& scene, id<MTLTexture>& depthMapTexture, id<MTLTexture>& gBuffer,
            id<MTLTexture>& rayVisibility, id<MTLTexture>& depthHierarchy, id<MTLTexture>& sceneColor,
            std::shared_ptr<MetalRayScene>& rayCache, PendingMeshes& pending)
        {
            id<MTLCommandBuffer> buffer = [queue commandBuffer];
            if (buffer == nil)
            {
                throw std::runtime_error("Metal commandBuffer allocation failed.");
            }

            rayCache = EncodeRayScene(buffer, scene.RayInstances, rayCache, pending);
            const auto& depthMap = scene.DepthMap;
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
                EncodeDraws(buffer, shadowPass, depthMap.Commands, depthMap, depthMapTexture, nil);
            }

            if (!scene.Geometry.empty())
            {
                EnsureSampledColor(queue.device, gBuffer, MTLPixelFormatRGBA32Float, target.width, target.height);

                MTLRenderPassDescriptor* geometry = [MTLRenderPassDescriptor renderPassDescriptor];
                geometry.colorAttachments[0].texture = gBuffer;
                geometry.colorAttachments[0].loadAction = MTLLoadActionClear;
                geometry.colorAttachments[0].storeAction = MTLStoreActionStore;
                geometry.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, -1);
                geometry.depthAttachment.texture = depth;
                geometry.depthAttachment.loadAction = MTLLoadActionClear;
                geometry.depthAttachment.storeAction = MTLStoreActionDontCare;
                geometry.depthAttachment.clearDepth = 1.0;
                EncodeDraws(buffer, geometry, scene.Geometry, depthMap, depthMapTexture, nil);
            }

            if (!scene.RayVisibility.empty())
            {
                EnsureSampledColor(queue.device, rayVisibility, MTLPixelFormatRG16Float, target.width, target.height);
                MTLRenderPassDescriptor* visibility = [MTLRenderPassDescriptor renderPassDescriptor];
                visibility.colorAttachments[0].texture = rayVisibility;
                visibility.colorAttachments[0].loadAction = MTLLoadActionDontCare;
                visibility.colorAttachments[0].storeAction = MTLStoreActionStore;
                EncodeDraws(buffer, visibility, scene.RayVisibility, depthMap, depthMapTexture, gBuffer, rayCache.get());
            }

            if (!scene.DepthHierarchy.empty())
            {
                const auto size = RhiDepthHierarchyPass::GetViewport(static_cast<uint32_t>(target.width),
                    static_cast<uint32_t>(target.height));
                EnsureSampledColor(queue.device, depthHierarchy, MTLPixelFormatRG32Float, size.Width, size.Height);
                MTLRenderPassDescriptor* hierarchy = [MTLRenderPassDescriptor renderPassDescriptor];
                hierarchy.colorAttachments[0].texture = depthHierarchy;
                hierarchy.colorAttachments[0].loadAction = MTLLoadActionDontCare;
                hierarchy.colorAttachments[0].storeAction = MTLStoreActionStore;
                EncodeDraws(buffer, hierarchy, scene.DepthHierarchy, depthMap, depthMapTexture, gBuffer);
            }

            if (!scene.SceneColor.empty())
            {
                EnsureSampledColor(queue.device, sceneColor, MTLPixelFormatRGBA16Float, target.width, target.height);
                MTLRenderPassDescriptor* lighting = [MTLRenderPassDescriptor renderPassDescriptor];
                lighting.colorAttachments[0].texture = sceneColor;
                lighting.colorAttachments[0].loadAction = MTLLoadActionDontCare;
                lighting.colorAttachments[0].storeAction = MTLStoreActionStore;
                EncodeDraws(buffer, lighting, scene.SceneColor, depthMap, depthMapTexture, gBuffer);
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
            EncodeDraws(buffer, pass, commands, depthMap, depthMapTexture, gBuffer, rayCache.get(), rayVisibility, depthHierarchy, sceneColor);
            return buffer;
        }

        static void EncodeDraws(id<MTLCommandBuffer> buffer, MTLRenderPassDescriptor* pass,
            std::span<const RhiDrawCommand> commands, const RhiDepthMapPass& depthMap, id<MTLTexture> depthMapTexture,
            id<MTLTexture> gBuffer, const MetalRayScene* rays = nullptr, id<MTLTexture> rayVisibility = nil,
            id<MTLTexture> depthHierarchy = nil, id<MTLTexture> sceneColor = nil)
        {
            id<MTLRenderCommandEncoder> encoder = [buffer renderCommandEncoderWithDescriptor:pass];
            if (encoder == nil)
            {
                throw std::runtime_error("Metal render command encoder allocation failed.");
            }

            [encoder setCullMode:MTLCullModeNone];
            if (rays)
            {
                for (id<MTLAccelerationStructure> mesh in rays->Meshes)
                {
                    [encoder useResource:mesh usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
                }
            }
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
                        [encoder setFragmentBytes:transform.data() length:sizeof(transform) atIndex:2];
                        [encoder setFragmentTexture:depthMapTexture atIndex:0];
                    }
                    else if (draw.Texture)
                    {
                        [encoder setFragmentTexture:draw.Texture->m_state->Texture atIndex:0];
                        [encoder setFragmentSamplerState:draw.Texture->m_state->Sampler atIndex:0];
                    }
                }
                if (draw.Pipeline->m_samplesGBuffer)
                {
                    [encoder setFragmentTexture:gBuffer atIndex:1];
                }
                if (draw.Pipeline->m_samplesRayVisibility)
                {
                    [encoder setFragmentTexture:rayVisibility atIndex:0];
                }
                if (draw.Pipeline->m_samplesDepthHierarchy)
                {
                    [encoder setFragmentTexture:depthHierarchy atIndex:4];
                }
                if (draw.Pipeline->m_samplesSceneColor)
                {
                    [encoder setFragmentTexture:sceneColor atIndex:5];
                }
                if (draw.Pipeline->m_samplesRayScene)
                {
                    [encoder setFragmentAccelerationStructure:rays->Acceleration atBufferIndex:2];
                    [encoder setFragmentBuffer:rays->Surfaces offset:0 atIndex:3];
                }
                [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:draw.FirstVertex vertexCount:draw.VertexCount];
            }

            [encoder endEncoding];
        }

        static void Complete(id<MTLCommandBuffer> buffer, const PendingMeshes& pending)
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
            for (const auto& [mesh, acceleration] : pending)
            {
                mesh->RayGeometry = [acceleration retain];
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
        id<MTLTexture> GBuffer = nil;
        id<MTLTexture> RayVisibility = nil;
        id<MTLTexture> DepthHierarchy = nil;
        id<MTLTexture> SceneColor = nil;
        std::shared_ptr<MetalRayScene> RayCache;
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
            [GBuffer release];
            [RayVisibility release];
            [DepthHierarchy release];
            [SceneColor release];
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
        const RhiScenePasses& scene)
    {
        check(m_state);
        auto& state = *m_state;
        const bool isMainThread = [NSThread isMainThread];
        if (isMainThread)
        {
            // Synchronous callers may present without a recent PlatformApplication surface query.
            if ([state.View layer] != state.Layer)
            {
                throw std::logic_error("The view no longer owns this swapchain's Metal layer.");
            }

            NSWindow* window = [state.View window];
            if (window == nil)
            {
                throw std::logic_error("The Metal presentation view is no longer attached to a window.");
            }

            if (![window isVisible] || [window isMiniaturized] || [state.View isHiddenOrHasHiddenAncestor])
            {
                return;
            }
        }

        @autoreleasepool
        {
            const CGSize extent = CGSizeMake(width, height);
            if (!CGSizeEqualToSize(state.Layer.drawableSize, extent))
            {
                state.Layer.drawableSize = extent;
            }

            id<CAMetalDrawable> drawable = [state.Layer nextDrawable];
            if (drawable == nil)
            {
                if (isMainThread)
                {
                    throw std::runtime_error("CAMetalLayer nextDrawable timed out or could not allocate a drawable.");
                }

                // The window can become hidden after its extent is captured on the main thread.
                return;
            }

            id<MTLTexture> drawableTexture = drawable.texture;
            if (drawableTexture.width != width || drawableTexture.height != height)
            {
                return;
            }

            if (state.Depth == nil || state.Depth.width != width || state.Depth.height != height)
            {
                const auto depth = MetalFrameEncoder::CreateDepth(state.Device->Device, width, height);
                [state.Depth release];
                state.Depth = depth;
            }

            auto rayCache = state.RayCache;
            MetalFrameEncoder::PendingMeshes pending;
            auto buffer = MetalFrameEncoder::Encode(state.Device->GraphicsQueue, drawableTexture,
                state.Depth, color, commands, scene, state.DepthMap, state.GBuffer, state.RayVisibility,
                state.DepthHierarchy, state.SceneColor, rayCache, pending);
            [buffer presentDrawable:drawable];
            MetalFrameEncoder::Complete(buffer, pending);
            state.RayCache = std::move(rayCache);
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
        id<MTLTexture> GBuffer = nil;
        id<MTLTexture> RayVisibility = nil;
        id<MTLTexture> DepthHierarchy = nil;
        id<MTLTexture> SceneColor = nil;
        std::shared_ptr<MetalRayScene> RayCache;
        id<MTLBuffer> Readback = nil;
        NSUInteger RowPitch = 0;

        ~State() noexcept
        {
            [Readback release];
            [DepthMap release];
            [GBuffer release];
            [RayVisibility release];
            [DepthHierarchy release];
            [SceneColor release];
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
            const RhiScenePasses& scene)
        {
            const auto width = Color.width;
            const auto height = Color.height;
            auto rayCache = RayCache;
            MetalFrameEncoder::PendingMeshes pending;
            auto buffer = MetalFrameEncoder::Encode(Device->GraphicsQueue, Color, Depth, color, commands, scene,
                DepthMap, GBuffer, RayVisibility, DepthHierarchy, SceneColor, rayCache, pending);
            id<MTLBlitCommandEncoder> blit = [buffer blitCommandEncoder];
            if (blit == nil)
            {
                throw std::runtime_error("Cannot allocate Metal readback encoder.");
            }

            [blit copyFromTexture:Color sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
                sourceSize:MTLSizeMake(width, height, 1) toBuffer:Readback destinationOffset:0
                destinationBytesPerRow:RowPitch destinationBytesPerImage:RowPitch * height];
            [blit endEncoding];
            MetalFrameEncoder::Complete(buffer, pending);
            RayCache = std::move(rayCache);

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

                auto pixels = m_state->Read(m_clearColor, m_commands, m_scenePasses);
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
