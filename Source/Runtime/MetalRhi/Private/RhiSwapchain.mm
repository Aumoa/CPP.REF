#include "RhiSwapchain.h"
#include "RhiOffscreenTarget.h"
#include "RhiDeviceState.h"
#include "RhiPipelineState.h"
#include "RhiTextureState.h"
#include "MetalGpuTimer.h"

#include "PlatformDefines.h"
#if PLATFORM_IOS
#import <UIKit/UIKit.h>
#else
#import <Cocoa/Cocoa.h>
#endif
#import <QuartzCore/CAMetalLayer.h>
#include <algorithm>
#include <cstring>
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
        static id<MTLTexture> CreateDepth(id<MTLDevice> device, NSUInteger width, NSUInteger height)
        {
            MTLTextureDescriptor* desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float
                width:width height:height mipmapped:NO];
            desc.usage = MTLTextureUsageRenderTarget;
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
            id<MTLAccelerationStructureCommandEncoder> encoder, MTLAccelerationStructureDescriptor* desc,
            RhiPipeline::State* deformingMesh = nullptr)
        {
            if (encoder == nil)
            {
                throw std::runtime_error("Cannot create Metal acceleration structure encoder.");
            }
            if (deformingMesh && deformingMesh->RayGeometry != nil)
            {
                const auto structure = deformingMesh->RayGeometry;
                [encoder refitAccelerationStructure:structure descriptor:desc destination:nil
                    scratchBuffer:deformingMesh->RayRefitScratch scratchBufferOffset:0];
                return structure;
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
            if (deformingMesh && sizes.refitScratchBufferSize != 0)
            {
                auto refitScratch = [device newBufferWithLength:sizes.refitScratchBufferSize
                    options:MTLResourceStorageModePrivate];
                if (refitScratch == nil)
                {
                    throw std::runtime_error("Cannot allocate Metal acceleration structure refit scratch.");
                }
                [deformingMesh->RayRefitScratch release];
                deformingMesh->RayRefitScratch = refitScratch;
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
                if (acceleration == nil || mesh.RayGeometryDirty)
                {
                    auto& built = pending[&mesh];
                    if (built == nil)
                    {
                        const bool isRefit = acceleration != nil;
                        if (isRefit && encoder != nil)
                        {
                            [encoder endEncoding];
                            encoder = nil;
                        }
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
                        const bool allowUpdate = source.Geometry->m_skinPaletteBytes != 0;
                        if (allowUpdate)
                        {
                            primitive.usage = MTLAccelerationStructureUsageRefit;
                        }
                        built = BuildAcceleration(buffer, encoder, primitive, allowUpdate ? &mesh : nullptr);
                        // Keep independent refits in separate passes. Initial builds still share an encoder.
                        if (isRefit)
                        {
                            [encoder endEncoding];
                            encoder = nil;
                        }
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
                    .mask = source.Mask,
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
            auto result = std::make_shared<MetalRayScene>();
            const auto surfaces = BuildRaySurfaceTable(instances);
            result->Surfaces = [buffer.device newBufferWithLength:surfaces.RowCount * sizeof(RhiRaySurfaceRow)
                options:MTLResourceStorageModeShared];
            if (result->Surfaces == nil)
            {
                throw std::runtime_error("Cannot allocate Metal ray surface table.");
            }
            std::memcpy([result->Surfaces contents], surfaces.Rows.data(), surfaces.Rows.size() * sizeof(RhiRaySurfaceRow));
            if (!surfaces.SkinNormals.empty())
            {
                id<MTLBlitCommandEncoder> blit = [buffer blitCommandEncoder];
                if (blit == nil)
                {
                    throw std::runtime_error("Cannot create Metal skin normal copy encoder.");
                }
                for (const auto& copy : surfaces.SkinNormals)
                {
                    [blit copyFromBuffer:copy.Geometry->m_state->VertexBuffer
                        sourceOffset:copy.VertexCount * sizeof(RhiVertex)
                        toBuffer:result->Surfaces destinationOffset:copy.DestinationRow * sizeof(RhiRaySurfaceRow)
                        size:copy.VertexCount * sizeof(RhiRaySurfaceRow)];
                }
                [blit endEncoding];
            }

            encoder = [buffer accelerationStructureCommandEncoder];
            result->Acceleration = [BuildAcceleration(buffer, encoder, top) retain];
            [encoder endEncoding];
            result->Meshes = [meshes copy];
            result->Instances.assign(instances.begin(), instances.end());
            return result;
        }

        static void EncodeSkinning(id<MTLCommandBuffer> buffer, std::span<const RhiSkinningJob> jobs, id<MTLBuffer> materials)
        {
            id<MTLComputeCommandEncoder> encoder = nil;
            for (const auto& job : jobs)
            {
                auto& skin = *job.Geometry->m_state;
                if (skin.SkinRevision == job.Revision)
                {
                    continue;
                }
                if (encoder == nil)
                {
                    encoder = [buffer computeCommandEncoder];
                    if (encoder == nil)
                    {
                        throw std::runtime_error("Cannot create Metal skinning encoder.");
                    }
                }

                std::memcpy([skin.SkinPalette contents], job.Palette.data(), job.Palette.size_bytes());
                const RhiSkinningConstants constants
                {
                    .VertexCount = job.Geometry->m_vertexCount,
                    .MaterialRow = job.MaterialRow,
                    .HasPose = static_cast<uint32_t>(job.HasPose),
                };
                [encoder setComputePipelineState:skin.SkinningPipeline];
                [encoder setBuffer:skin.SkinVertices offset:0 atIndex:0];
                [encoder setBytes:&constants length:sizeof(constants) atIndex:1];
                [encoder setBuffer:skin.SkinPalette offset:0 atIndex:2];
                [encoder setBuffer:skin.VertexBuffer offset:0 atIndex:3];
                if (job.Geometry->m_usesSurfaceMaterials)
                {
                    [encoder setBuffer:materials offset:0 atIndex:9];
                }
                const auto groups = (constants.VertexCount + kSkinningGroupSize - 1) / kSkinningGroupSize;
                [encoder dispatchThreadgroups:MTLSizeMake(std::min(groups, kSkinningMaxGroupsX),
                    (groups + kSkinningMaxGroupsX - 1) / kSkinningMaxGroupsX, 1)
                    threadsPerThreadgroup:MTLSizeMake(kSkinningGroupSize, 1, 1)];
                skin.RayGeometryDirty = true;
            }
            [encoder endEncoding];
        }

        static void EnsureSampledColor(id<MTLDevice> device, id<MTLTexture>& texture, MTLPixelFormat format,
            NSUInteger width, NSUInteger height, MTLTextureUsage writeUsage = MTLTextureUsageRenderTarget)
        {
            if (texture != nil && texture.width == width && texture.height == height && texture.pixelFormat == format &&
                (texture.usage & writeUsage) == writeUsage)
            {
                return;
            }

            MTLTextureDescriptor* desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:
                format width:width height:height mipmapped:NO];
            desc.usage = writeUsage | MTLTextureUsageShaderRead;
            desc.storageMode = MTLStorageModePrivate;
            auto replacement = [device newTextureWithDescriptor:desc];
            if (replacement == nil)
            {
                throw std::runtime_error("Cannot allocate Metal sampled color attachment.");
            }
            [texture release];
            texture = replacement;
        }

        static void EncodeRayDispatch(id<MTLCommandBuffer> buffer, std::span<const RhiDrawCommand> draws,
            id<MTLTexture> gBuffer, id<MTLTexture> output, const MetalRayScene& rays, MetalGpuTimer& timer,
            id<MTLBuffer> materials)
        {
            MTLComputePassDescriptor* pass = [MTLComputePassDescriptor computePassDescriptor];
            timer.Attach(pass, kLightingGpuPasses[LightingEffectIndex(draws.front().Pipeline->m_lightingEffect)]);
            id<MTLComputeCommandEncoder> encoder = [buffer computeCommandEncoderWithDescriptor:pass];
            if (encoder == nil)
            {
                throw std::runtime_error("Cannot create Metal ray compute encoder.");
            }

            [encoder setTexture:gBuffer atIndex:1];
            [encoder setTexture:output atIndex:4];
            [encoder setAccelerationStructure:rays.Acceleration atBufferIndex:2];
            [encoder setBuffer:rays.Surfaces offset:0 atIndex:3];
            [encoder setBuffer:materials offset:0 atIndex:9];
            for (id<MTLAccelerationStructure> mesh in rays.Meshes)
            {
                [encoder useResource:mesh usage:MTLResourceUsageRead];
            }

            // Matches the ray effect compute entries. The kernel guards partial groups.
            constexpr NSUInteger kGroupSize = 8;
            for (const auto& draw : draws)
            {
                [encoder setComputePipelineState:draw.Pipeline->m_state->RayPipeline];
                if (draw.Texture)
                {
                    [encoder setTexture:draw.Texture->m_state->Texture atIndex:0];
                }
                if (draw.RayTransparency)
                {
                    [encoder setTexture:draw.RayTransparency->SceneColor->m_state->Texture atIndex:8];
                }
                [encoder setBytes:draw.Constants.data() length:sizeof(draw.Constants) atIndex:1];
                const auto groups = MTLSizeMake((draw.Viewport.Width + kGroupSize - 1) / kGroupSize,
                    (draw.Viewport.Height + kGroupSize - 1) / kGroupSize, 1);
                [encoder dispatchThreadgroups:groups threadsPerThreadgroup:MTLSizeMake(kGroupSize, kGroupSize, 1)];
            }
            [encoder endEncoding];
        }

        static id<MTLCommandBuffer> Encode(id<MTLCommandQueue> queue, id<MTLTexture> target, id<MTLTexture> depth,
            const std::array<float, 4>& color, std::span<const RhiDrawCommand> commands,
            const RhiFramePasses& scene, id<MTLTexture>& gBuffer, id<MTLTexture>& depthMap,
            std::array<id<MTLTexture>, kLightingEffectCount>& rayOutputs,
            std::shared_ptr<MetalRayScene>& rayCache, PendingMeshes& pending, MetalGpuTimer& timer)
        {
            id<MTLCommandBuffer> buffer = [queue commandBuffer];
            if (buffer == nil)
            {
                throw std::runtime_error("Metal commandBuffer allocation failed.");
            }

            timer.Begin(queue.device, scene.Profiler);
            id<MTLBuffer> materials = nil;
            if (!scene.SurfaceMaterials.empty())
            {
                materials = [[queue.device newBufferWithBytes:scene.SurfaceMaterials.data()
                    length:scene.SurfaceMaterials.size() * sizeof(RhiRaySurfaceRow)
                    options:MTLResourceStorageModeShared] autorelease];
                if (materials == nil)
                {
                    throw std::runtime_error("Cannot allocate Metal surface materials.");
                }
            }
            EncodeSkinning(buffer, scene.Skinning, materials);
            rayCache = EncodeRayScene(buffer, scene.RayInstances, rayCache, pending);

            if (scene.UsesGBuffer)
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
                timer.Attach(geometry, RhiGpuPass::GBuffer);
                EncodeDraws(buffer, geometry, scene.GBuffer, nil, materials);
            }

            if (!scene.DepthMap.Commands.empty())
            {
                constexpr auto size = RhiDepthMapPass::kResolution;
                EnsureSampledColor(queue.device, depthMap, MTLPixelFormatDepth32Float, size, size);
                auto* mapPass = [MTLRenderPassDescriptor renderPassDescriptor];
                mapPass.depthAttachment.texture = depthMap;
                mapPass.depthAttachment.loadAction = MTLLoadActionClear;
                mapPass.depthAttachment.storeAction = MTLStoreActionStore;
                mapPass.depthAttachment.clearDepth = 1.0;
                timer.Attach(mapPass, RhiGpuPass::Shadow, true, false);
                EncodeDraws(buffer, mapPass, scene.DepthMap.Commands, nil);
            }
            const auto opaqueScenePasses = scene.GetOpaqueScenePasses();
            for (const auto kind : RhiFramePasses::EffectOrder)
            {
                if (kind == RhiLightingEffect::Transparency)
                {
                    for (const auto& pass : opaqueScenePasses)
                    {
                        auto* opaque = [MTLRenderPassDescriptor renderPassDescriptor];
                        opaque.colorAttachments[0].texture = pass.Target->m_state->Texture;
                        opaque.colorAttachments[0].loadAction = MTLLoadActionClear;
                        opaque.colorAttachments[0].storeAction = MTLStoreActionStore;
                        opaque.colorAttachments[0].clearColor = MTLClearColorMake(color[0], color[1], color[2], color[3]);
                        opaque.depthAttachment.texture = depth;
                        opaque.depthAttachment.loadAction = MTLLoadActionClear;
                        opaque.depthAttachment.storeAction = MTLStoreActionDontCare;
                        timer.Attach(opaque, RhiGpuPass::SceneColor, &pass == &opaqueScenePasses.front(), false);
                        EncodeDraws(buffer, opaque, pass.Commands, gBuffer, materials, rayCache.get(),
                            rayOutputs[0], rayOutputs[2], rayOutputs[1], nil, &rayOutputs);
                    }
                }
                const auto effect = LightingEffectIndex(kind);
                const auto& draws = scene.LightingEffects[effect];
                if (scene.UsesGBuffer && (effect < LightingEffectIndex(RhiLightingEffect::Transparency) || !draws.empty()))
                {
                    const auto format = !draws.empty() && draws.front().Pipeline->m_dispatchesRays ? MTLPixelFormatRGBA16Float :
                        effect >= LightingEffectIndex(RhiLightingEffect::Reflection) ? MTLPixelFormatRGBA16Float : MTLPixelFormatRG16Float;
                    EnsureSampledColor(queue.device, rayOutputs[effect], format, target.width, target.height,
                        MTLTextureUsageRenderTarget | MTLTextureUsageShaderWrite);
                }
                if (draws.empty())
                {
                    continue;
                }
                if (draws.front().Pipeline->m_dispatchesRays)
                {
                    EnsureSampledColor(queue.device, rayOutputs[effect], MTLPixelFormatRGBA16Float,
                        target.width, target.height, MTLTextureUsageRenderTarget | MTLTextureUsageShaderWrite);
                    EncodeRayDispatch(buffer, draws, gBuffer, rayOutputs[effect], *rayCache, timer, materials);
                }
                else
                {
                    const auto format = effect >= LightingEffectIndex(RhiLightingEffect::Reflection) ?
                        MTLPixelFormatRGBA16Float : MTLPixelFormatRG16Float;
                    EnsureSampledColor(queue.device, rayOutputs[effect], format, target.width, target.height);
                    MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
                    pass.colorAttachments[0].texture = rayOutputs[effect];
                    pass.colorAttachments[0].loadAction = MTLLoadActionDontCare;
                    pass.colorAttachments[0].storeAction = MTLStoreActionStore;
                    timer.Attach(pass, kLightingGpuPasses[effect],
                        effect != LightingEffectIndex(RhiLightingEffect::Shadow) || scene.DepthMap.Commands.empty());
                    EncodeDraws(buffer, pass, draws, gBuffer, materials, rayCache.get(), nil, nil, nil, depthMap);
                }
            }

            MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
            pass.colorAttachments[0].texture = scene.SceneColorTarget ? scene.SceneColorTarget->m_state->Texture : target;
            pass.colorAttachments[0].loadAction = MTLLoadActionClear;
            pass.colorAttachments[0].storeAction = MTLStoreActionStore;
            pass.colorAttachments[0].clearColor = MTLClearColorMake(color[0], color[1], color[2], color[3]);
            pass.depthAttachment.texture = depth;
            pass.depthAttachment.loadAction = MTLLoadActionClear;
            pass.depthAttachment.storeAction = MTLStoreActionDontCare;
            pass.depthAttachment.clearDepth = 1.0;
            timer.Attach(pass, RhiGpuPass::SceneColor, opaqueScenePasses.empty());
            EncodeDraws(buffer, pass, commands, gBuffer, materials, rayCache.get(), rayOutputs[0], rayOutputs[2], rayOutputs[1], nil, &rayOutputs);
            if (scene.SceneColorTarget)
            {
                for (std::size_t index = 0; index < scene.PostProcess.size(); ++index)
                {
                    const auto& post = scene.PostProcess[index];
                    auto* postPass = [MTLRenderPassDescriptor renderPassDescriptor];
                    postPass.colorAttachments[0].texture = post.Target ? post.Target->m_state->Texture : target;
                    postPass.colorAttachments[0].loadAction = MTLLoadActionClear;
                    postPass.colorAttachments[0].storeAction = MTLStoreActionStore;
                    if (!post.Target)
                    {
                        postPass.colorAttachments[0].clearColor = pass.colorAttachments[0].clearColor;
                        postPass.depthAttachment.texture = depth;
                        postPass.depthAttachment.loadAction = MTLLoadActionDontCare;
                    }
                    const bool startsTiming = scene.StartsPostProcessTiming(index);
                    const bool endsTiming = scene.EndsPostProcessTiming(index);
                    if (startsTiming || endsTiming)
                    {
                        timer.Attach(postPass, *post.Timing, startsTiming, endsTiming);
                    }
                    EncodeDraws(buffer, postPass, post.Commands, gBuffer);
                }
                pass.colorAttachments[0].texture = target;
            }
            bool firstTexturePass = true;
            for (const auto& texturePass : scene.TexturePasses)
            {
                auto* textureDesc = [MTLRenderPassDescriptor renderPassDescriptor];
                textureDesc.colorAttachments[0].texture = texturePass.Target->m_state->Texture;
                textureDesc.colorAttachments[0].loadAction = MTLLoadActionClear;
                textureDesc.colorAttachments[0].storeAction = MTLStoreActionStore;
                textureDesc.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 0);
                if (firstTexturePass)
                {
                    timer.Attach(textureDesc, RhiGpuPass::Overlay, true, false);
                    firstTexturePass = false;
                }
                EncodeDraws(buffer, textureDesc, texturePass.Commands, nil);
            }
            if (!scene.Overlay.empty() || !scene.TexturePasses.empty())
            {
                pass.colorAttachments[0].loadAction = MTLLoadActionLoad;
                // Display overlays do not test depth; start an independent encoder without clearing scene color.
                timer.Attach(pass, RhiGpuPass::Overlay, firstTexturePass, true);
                EncodeDraws(buffer, pass, scene.Overlay, gBuffer);
            }
            return buffer;
        }

        static void EncodeDraws(id<MTLCommandBuffer> buffer, MTLRenderPassDescriptor* pass,
            std::span<const RhiDrawCommand> commands, id<MTLTexture> gBuffer, id<MTLBuffer> materials = nil,
            const MetalRayScene* rays = nullptr, id<MTLTexture> rayVisibility = nil, id<MTLTexture> rayReflections = nil,
            id<MTLTexture> ambientOcclusion = nil, id<MTLTexture> depthMap = nil,
            const std::array<id<MTLTexture>, kLightingEffectCount>* colorSources = nullptr)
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
                if (draw.Pipeline->m_usesSurfaceMaterials)
                {
                    [encoder setVertexBuffer:materials offset:0 atIndex:9];
                    [encoder setFragmentBuffer:materials offset:0 atIndex:9];
                }
                if (draw.RayTransparency)
                {
                    [encoder setFragmentTexture:draw.RayTransparency->SceneColor->m_state->Texture atIndex:8];
                }
                if (draw.RayTransparency && draw.Pipeline->m_writesHdrSceneColor)
                {
                    std::array<float, kRaySurfaceConstantBytes / sizeof(float)> constants;
                    const auto tail = std::copy(draw.Constants.begin(), draw.Constants.end(), constants.begin());
                    const auto& extra = draw.RayTransparency->SurfaceConstants;
                    std::copy(extra.begin(), extra.end(), tail);
                    [encoder setFragmentBytes:constants.data() length:sizeof(constants) atIndex:1];
                }
                else
                {
                    [encoder setFragmentBytes:draw.Constants.data() length:sizeof(draw.Constants) atIndex:1];
                }
                for (std::size_t slot = 0; slot < draw.Pipeline->m_textures.size(); ++slot)
                {
                    if (const auto& texture = draw.Pipeline->m_textures[slot])
                    {
                        [encoder setFragmentTexture:texture->m_state->Texture atIndex:slot];
                        [encoder setFragmentSamplerState:pipeline.TextureSampler atIndex:0];
                    }
                }
                if (draw.Texture)
                {
                    [encoder setFragmentTexture:draw.Texture->m_state->Texture atIndex:0];
                    [encoder setFragmentSamplerState:draw.Texture->m_state->Sampler atIndex:0];
                }
                if (draw.Pipeline->m_samplesDepthMap)
                {
                    [encoder setFragmentTexture:depthMap atIndex:6];
                }
                if (draw.Pipeline->m_samplesGBuffer)
                {
                    [encoder setFragmentTexture:gBuffer atIndex:1];
                }
                if (draw.Pipeline->m_colorSource)
                {
                    [encoder setFragmentTexture:(*colorSources)[LightingEffectIndex(*draw.Pipeline->m_colorSource)] atIndex:0];
                }
                if (draw.Pipeline->m_samplesVisibility)
                {
                    [encoder setFragmentTexture:rayVisibility atIndex:0];
                    [encoder setFragmentTexture:ambientOcclusion atIndex:5];
                }
                if (draw.Pipeline->m_samplesReflections)
                {
                    [encoder setFragmentTexture:rayReflections atIndex:4];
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

        static void Complete(id<MTLCommandBuffer> buffer, const PendingMeshes& pending,
            std::span<const RhiSkinningJob> jobs)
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
                [acceleration retain];
                [mesh->RayGeometry release];
                mesh->RayGeometry = acceleration;
                mesh->RayGeometryDirty = false;
            }
            for (const auto& job : jobs)
            {
                job.Geometry->m_state->SkinRevision = job.Revision;
            }
        }
    };

    struct RhiSwapchain::State
    {
        std::shared_ptr<RhiDevice::State> Device;
#if PLATFORM_IOS
        UIView* View = nil;
#else
        NSView* View = nil;
        CALayer* PreviousLayer = nil;
        bool PreviouslyWantedLayer = false;
#endif
        CAMetalLayer* Layer = nil;
        id<MTLTexture> Depth = nil;
        id<MTLTexture> GBuffer = nil;
        id<MTLTexture> DepthMap = nil;
        std::array<id<MTLTexture>, kLightingEffectCount> EffectOutputs{};
        MetalGpuTimer GpuTimer;
        std::shared_ptr<MetalRayScene> RayCache;

        ~State() noexcept
        {
#if PLATFORM_IOS
            [Layer removeFromSuperlayer];
#else
            if (View != nil && [View layer] == Layer)
            {
                [View setLayer:PreviousLayer];
                [View setWantsLayer:PreviouslyWantedLayer];
            }

            [PreviousLayer release];
#endif
            [GBuffer release];
            [DepthMap release];
            for (auto output : EffectOutputs)
            {
                [output release];
            }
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

        if (m_state || !device.IsInitialized() || device.m_state->Surface.System == WindowSystem::Unknown)
        {
            throw std::logic_error("A fresh swapchain and a window-backed device are required.");
        }

        @autoreleasepool
        {
            auto* view = reinterpret_cast<decltype(State::View)>(device.m_state->Surface.WindowHandle);
            if ([view window] == nil || [[view layer] isKindOfClass:[CAMetalLayer class]])
            {
                throw std::logic_error("Metal requires an attached view without an existing Metal layer.");
            }

            auto state = std::make_unique<State>();
            state->Device = device.m_state;
#if PLATFORM_MACOS
            state->PreviousLayer = [[view layer] retain];
            state->PreviouslyWantedLayer = [view wantsLayer];
#endif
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
            layer.opaque = YES;
            state->View = view;
#if PLATFORM_IOS
            // UIKit owns the view's backing layer. Attach only our presentation layer.
            [view.layer addSublayer:layer];
#else
            layer.displaySyncEnabled = NO;
            layer.frame = [view bounds];
            layer.autoresizingMask = kCALayerWidthSizable | kCALayerHeightSizable;
            layer.contentsScale = [[view window] backingScaleFactor];
            const NSSize extent = [view convertSizeToBacking:[view bounds].size];
            if (extent.width > 0 && extent.height > 0)
            {
                layer.drawableSize = extent;
            }

            [view setLayer:layer];
            [view setWantsLayer:YES];
#endif
            m_deviceIdentity = device.m_state.get();
            m_state = std::move(state);
        }
    }

    void RhiSwapchain::PresentNative(uint32_t width, uint32_t height,
        const std::array<float, 4>& color, std::span<const RhiDrawCommand> commands,
        const RhiFramePasses& scene)
    {
        check(m_state);
        auto& state = *m_state;
        const bool isMainThread = [NSThread isMainThread];
        if (isMainThread)
        {
#if PLATFORM_IOS
            UIView* view = state.View;
            if (!view.window || view.window.hidden || view.hidden)
            {
                return;
            }
            [CATransaction begin];
            [CATransaction setDisableActions:YES];
            state.Layer.frame = view.bounds;
            state.Layer.contentsScale = view.traitCollection.displayScale;
            [CATransaction commit];
#else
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
#endif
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
                state.Depth, color, commands, scene, state.GBuffer, state.DepthMap, state.EffectOutputs, rayCache, pending, state.GpuTimer);
            [buffer presentDrawable:drawable];
            MetalFrameEncoder::Complete(buffer, pending, scene.Skinning);
            state.GpuTimer.Publish(buffer);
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
        id<MTLTexture> GBuffer = nil;
        id<MTLTexture> DepthMap = nil;
        std::array<id<MTLTexture>, kLightingEffectCount> EffectOutputs{};
        MetalGpuTimer GpuTimer;
        std::shared_ptr<MetalRayScene> RayCache;
        id<MTLBuffer> Readback = nil;
        NSUInteger RowPitch = 0;

        ~State() noexcept
        {
            [Readback release];
            [GBuffer release];
            [DepthMap release];
            for (auto output : EffectOutputs)
            {
                [output release];
            }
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
            const RhiFramePasses& scene)
        {
            const auto width = Color.width;
            const auto height = Color.height;
            auto rayCache = RayCache;
            MetalFrameEncoder::PendingMeshes pending;
            auto buffer = MetalFrameEncoder::Encode(Device->GraphicsQueue, Color, Depth, color, commands, scene,
                GBuffer, DepthMap, EffectOutputs, rayCache, pending, GpuTimer);
            id<MTLBlitCommandEncoder> blit = [buffer blitCommandEncoder];
            if (blit == nil)
            {
                throw std::runtime_error("Cannot allocate Metal readback encoder.");
            }

            [blit copyFromTexture:Color sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
                sourceSize:MTLSizeMake(width, height, 1) toBuffer:Readback destinationOffset:0
                destinationBytesPerRow:RowPitch destinationBytesPerImage:RowPitch * height];
            [blit endEncoding];
            MetalFrameEncoder::Complete(buffer, pending, scene.Skinning);
            GpuTimer.Publish(buffer);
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

                auto pixels = m_state->Read(m_clearColor, m_framePasses.SceneColor, m_framePasses);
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
