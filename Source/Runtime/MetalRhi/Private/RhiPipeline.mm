#include "RhiPipelineState.h"
#include "RhiFrame.h"

#include <stdexcept>
#include <string>
#include <utility>

namespace libe
{
    namespace
    {
        std::runtime_error MetalError(const char* operation, NSError* error)
        {
            const char* diagnostic = [[error localizedDescription] UTF8String];
            return std::runtime_error(std::string(operation) + ": " +
                (diagnostic != nullptr ? diagnostic : "Metal returned no diagnostic"));
        }

        id<MTLLibrary> LoadLibrary(id<MTLDevice> device, std::span<const std::byte> bytes)
        {
            dispatch_data_t data = dispatch_data_create(bytes.data(), bytes.size(),
                dispatch_get_main_queue(), DISPATCH_DATA_DESTRUCTOR_DEFAULT);
            if (data == nullptr)
            {
                throw std::runtime_error("Cannot allocate Metal library data.");
            }

            NSError* error = nil;
            id<MTLLibrary> library = [[device newLibraryWithData:data error:&error] autorelease];
            dispatch_release(data);
            if (library == nil)
            {
                throw MetalError("Load Metal library", error);
            }

            return library;
        }

        id<MTLFunction> FindFunction(id<MTLLibrary> library, std::string_view entry, MTLFunctionType type)
        {
            NSString* name = [[[NSString alloc] initWithBytes:entry.data() length:entry.size()
                encoding:NSUTF8StringEncoding] autorelease];
            id<MTLFunction> function = name != nil ? [[library newFunctionWithName:name] autorelease] : nil;
            if (function == nil || function.functionType != type)
            {
                throw std::invalid_argument("Missing Metal function or incorrect shader stage: " + std::string(entry));
            }

            return function;
        }
    }

    RhiPipeline::RhiPipeline() noexcept = default;
    RhiPipeline::~RhiPipeline() noexcept = default;

    void RhiPipeline::Initialize(RhiDevice& device, const RhiPipelineDesc& desc)
    {
        ValidateDescription(device, desc);

        const auto& geometry = desc.GeometrySource;
        const bool hasSkinning = !desc.Skinning.Vertices.empty();
        const bool hasVertices = geometry || !desc.Vertices.empty() || hasSkinning;
        @autoreleasepool
        {
            auto state = std::make_unique<State>();
            state->Device = device.m_state;
            id<MTLDevice> native = state->Device->Device;
            if (!desc.RayTracingLibrary.empty())
            {
                id<MTLLibrary> library = LoadLibrary(native, desc.RayTracingLibrary);
                id<MTLFunction> kernel = FindFunction(library, desc.RayEntryPoint, MTLFunctionTypeKernel);
                NSError* error = nil;
                state->RayPipeline = [native newComputePipelineStateWithFunction:kernel error:&error];
                if (state->RayPipeline == nil)
                {
                    throw MetalError("Create Metal ray compute pipeline", error);
                }

                SetDrawContract(device, desc);
                m_state = std::move(state);
                return;
            }

            if (desc.Vertices.size_bytes() > native.maxBufferLength)
            {
                throw std::invalid_argument("Metal vertex buffer exceeds the device limit.");
            }

            id<MTLLibrary> vertexLibrary = LoadLibrary(native, desc.VertexShader);
            MTLRenderPipelineDescriptor* pipeline = [[[MTLRenderPipelineDescriptor alloc] init] autorelease];
            pipeline.vertexFunction = FindFunction(vertexLibrary, desc.VertexEntryPoint, MTLFunctionTypeVertex);
            pipeline.depthAttachmentPixelFormat = (desc.WritesTexture || desc.LightingEffect != RhiLightingEffect::None) ?
                MTLPixelFormatInvalid : MTLPixelFormatDepth32Float;
            pipeline.rasterSampleCount = 1;
            if (!desc.DepthOnly)
            {
                id<MTLLibrary> pixelLibrary = desc.VertexShader.data() == desc.PixelShader.data() &&
                    desc.VertexShader.size() == desc.PixelShader.size()
                    ? vertexLibrary : LoadLibrary(native, desc.PixelShader);
                pipeline.fragmentFunction = FindFunction(pixelLibrary, desc.PixelEntryPoint, MTLFunctionTypeFragment);
            }
            auto* color = pipeline.colorAttachments[0];
            const auto textureFormat = desc.TextureFormat == RhiTextureFormat::R16Float ? MTLPixelFormatR16Float
                : desc.TextureFormat == RhiTextureFormat::R32Float ? MTLPixelFormatR32Float
                : desc.TextureFormat == RhiTextureFormat::Rgba16Float ? MTLPixelFormatRGBA16Float
                : desc.TextureFormat == RhiTextureFormat::Rgba8Srgb ? MTLPixelFormatBGRA8Unorm_sRGB
                : MTLPixelFormatRGBA8Unorm;
            color.pixelFormat = desc.WritesTexture ? textureFormat
                : desc.DepthOnly ? MTLPixelFormatInvalid
                : desc.WritesGBuffer ? MTLPixelFormatRGBA32Float
                : desc.LightingEffect >= RhiLightingEffect::Reflection || desc.WritesHdrSceneColor ? MTLPixelFormatRGBA16Float
                : desc.LightingEffect != RhiLightingEffect::None ? MTLPixelFormatRG16Float : MTLPixelFormatBGRA8Unorm_sRGB;
            color.blendingEnabled = desc.AlphaBlend;
            color.sourceRGBBlendFactor = desc.AlphaBlend ? MTLBlendFactorSourceAlpha : MTLBlendFactorOne;
            color.destinationRGBBlendFactor = desc.AlphaBlend ? MTLBlendFactorOneMinusSourceAlpha : MTLBlendFactorZero;
            color.rgbBlendOperation = MTLBlendOperationAdd;
            color.sourceAlphaBlendFactor = MTLBlendFactorOne;
            color.destinationAlphaBlendFactor = desc.AlphaBlend ? MTLBlendFactorOneMinusSourceAlpha : MTLBlendFactorZero;
            color.alphaBlendOperation = MTLBlendOperationAdd;
            color.writeMask = MTLColorWriteMaskAll;
            if (hasVertices)
            {
                MTLVertexDescriptor* layout = [MTLVertexDescriptor vertexDescriptor];
                layout.attributes[0].format = MTLVertexFormatFloat3;
                layout.attributes[0].offset = offsetof(RhiVertex, Position);
                layout.attributes[0].bufferIndex = 0;
                layout.attributes[1].format = MTLVertexFormatFloat3;
                layout.attributes[1].offset = offsetof(RhiVertex, Color);
                layout.attributes[1].bufferIndex = 0;
                if (desc.UsesVertexNormal)
                {
                    layout.attributes[2].format = MTLVertexFormatFloat3;
                    layout.attributes[2].offset = offsetof(RhiVertex, Normal);
                    layout.attributes[2].bufferIndex = 0;
                }
                layout.layouts[0].stride = sizeof(RhiVertex);
                layout.layouts[0].stepFunction = MTLVertexStepFunctionPerVertex;
                pipeline.vertexDescriptor = layout;
                if (hasSkinning)
                {
                    static_assert(sizeof(RhiVertex) == 36 && sizeof(RhiSkinVertex) == 64);
                    const auto& skin = desc.Skinning;
                    const auto bytes = skin.Vertices.size() * (sizeof(RhiVertex) + sizeof(RhiRaySurfaceRow));
                    if (bytes > native.maxBufferLength || skin.Vertices.size_bytes() > native.maxBufferLength ||
                        skin.PaletteBytes > native.maxBufferLength)
                    {
                        throw std::invalid_argument("Metal skinning buffer exceeds the device limit.");
                    }

                    id<MTLLibrary> library = LoadLibrary(native, skin.Shader);
                    id<MTLFunction> kernel = FindFunction(library, "SkinVertices", MTLFunctionTypeKernel);
                    NSError* error = nil;
                    state->SkinningPipeline = [native newComputePipelineStateWithFunction:kernel error:&error];
                    if (state->SkinningPipeline == nil)
                    {
                        throw MetalError("Create Metal skinning pipeline", error);
                    }
                    state->SkinVertices = [native newBufferWithBytes:skin.Vertices.data()
                        length:skin.Vertices.size_bytes() options:MTLResourceStorageModeShared];
                    state->SkinPalette = [native newBufferWithLength:skin.PaletteBytes options:MTLResourceStorageModeShared];
                    state->VertexBuffer = [native newBufferWithLength:bytes options:MTLResourceStorageModePrivate];
                    if (state->SkinVertices == nil || state->SkinPalette == nil)
                    {
                        throw std::runtime_error("Cannot allocate Metal skinning input.");
                    }
                }
                else
                {
                    state->VertexBuffer = geometry ? [geometry->m_state->VertexBuffer retain]
                        : [native newBufferWithBytes:desc.Vertices.data()
                            length:desc.Vertices.size_bytes() options:MTLResourceStorageModeShared];
                }
                if (state->VertexBuffer == nil)
                {
                    throw std::runtime_error("Cannot allocate Metal vertex buffer.");
                }
            }

            NSError* error = nil;
            state->Pipeline = [native newRenderPipelineStateWithDescriptor:pipeline error:&error];
            if (state->Pipeline == nil)
            {
                throw MetalError("Create Metal render pipeline", error);
            }

            if (desc.Textures[0])
            {
                MTLSamplerDescriptor* sampler = [[[MTLSamplerDescriptor alloc] init] autorelease];
                sampler.minFilter = MTLSamplerMinMagFilterLinear;
                sampler.magFilter = MTLSamplerMinMagFilterLinear;
                sampler.mipFilter = MTLSamplerMipFilterNotMipmapped;
                sampler.sAddressMode = MTLSamplerAddressModeClampToEdge;
                sampler.tAddressMode = MTLSamplerAddressModeClampToEdge;
                sampler.rAddressMode = MTLSamplerAddressModeClampToEdge;
                state->TextureSampler = [native newSamplerStateWithDescriptor:sampler];
                if (state->TextureSampler == nil)
                {
                    throw std::runtime_error("Cannot create immutable texture sampler.");
                }
            }
            MTLDepthStencilDescriptor* depth = [[[MTLDepthStencilDescriptor alloc] init] autorelease];
            depth.depthCompareFunction = desc.DepthTest ? MTLCompareFunctionLess : MTLCompareFunctionAlways;
            depth.depthWriteEnabled = desc.DepthTest;
            state->DepthState = [native newDepthStencilStateWithDescriptor:depth];
            if (state->DepthState == nil)
            {
                throw std::runtime_error("Cannot create Metal depth state.");
            }

            SetDrawContract(device, desc);
            m_state = std::move(state);
        }
    }
}
