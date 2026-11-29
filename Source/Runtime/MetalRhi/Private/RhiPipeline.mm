#include "RhiPipelineState.h"

#include <limits>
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
        if (m_state || !device.IsInitialized())
        {
            throw std::logic_error("A fresh pipeline and initialized device are required.");
        }
        const auto& geometry = desc.GeometrySource;
        if (geometry && (!desc.Vertices.empty() || geometry->m_deviceIdentity != device.m_state.get() ||
            geometry->m_vertexCount == 0 || (desc.WritesGBuffer && !geometry->m_writesGBuffer)))
        {
            throw std::invalid_argument("Invalid source for shared pipeline geometry.");
        }
        const bool hasVertices = geometry || !desc.Vertices.empty();
        if (desc.VertexShader.empty() || desc.PixelShader.empty() != desc.DepthOnly ||
            (desc.DepthOnly && (!desc.DepthTest || desc.AlphaBlend || desc.SamplesTexture || desc.SamplesDepthMap)) ||
            (desc.SamplesTexture && (desc.SamplesDepthMap || desc.SamplesGBuffer)) ||
                (desc.WritesRayVisibility && (!desc.SamplesRayScene || desc.AlphaBlend)) ||
                (desc.SamplesRayVisibility && (!desc.SamplesGBuffer || desc.SamplesDepthMap || desc.SamplesRayScene)) ||
                (desc.WritesGBuffer && (!desc.DepthTest || desc.DepthOnly || desc.AlphaBlend ||
                    desc.SamplesTexture || desc.SamplesDepthMap || desc.SamplesGBuffer)) ||
                (desc.SamplesGBuffer && (desc.DepthOnly || desc.DepthTest || hasVertices)) ||
                (desc.SamplesRayScene && (!desc.SamplesGBuffer || desc.SamplesDepthMap ||
                    !device.m_state->Device.supportsRaytracingFromRender)) ||
            desc.Vertices.size_bytes() > std::numeric_limits<uint32_t>::max() ||
            desc.VertexEntryPoint.empty() || (!desc.DepthOnly && desc.PixelEntryPoint.empty()) ||
            desc.VertexEntryPoint.find('\0') != std::string_view::npos ||
            desc.PixelEntryPoint.find('\0') != std::string_view::npos)
        {
            throw std::invalid_argument("Invalid Metal graphics pipeline description.");
        }
        @autoreleasepool
        {
            auto state = std::make_unique<State>();
            state->Device = device.m_state;
            id<MTLDevice> native = state->Device->Device;
            if (desc.Vertices.size_bytes() > native.maxBufferLength)
            {
                throw std::invalid_argument("Metal vertex buffer exceeds the device limit.");
            }

            id<MTLLibrary> vertexLibrary = LoadLibrary(native, desc.VertexShader);
            MTLRenderPipelineDescriptor* pipeline = [[[MTLRenderPipelineDescriptor alloc] init] autorelease];
            pipeline.vertexFunction = FindFunction(vertexLibrary, desc.VertexEntryPoint, MTLFunctionTypeVertex);
            pipeline.depthAttachmentPixelFormat = desc.WritesRayVisibility ? MTLPixelFormatInvalid : MTLPixelFormatDepth32Float;
            pipeline.rasterSampleCount = 1;
            if (!desc.DepthOnly)
            {
                id<MTLLibrary> pixelLibrary = desc.VertexShader.data() == desc.PixelShader.data() &&
                    desc.VertexShader.size() == desc.PixelShader.size()
                    ? vertexLibrary : LoadLibrary(native, desc.PixelShader);
                pipeline.fragmentFunction = FindFunction(pixelLibrary, desc.PixelEntryPoint, MTLFunctionTypeFragment);
                auto* color = pipeline.colorAttachments[0];
                color.pixelFormat = desc.WritesGBuffer ? MTLPixelFormatRGBA32Float :
                    (desc.WritesRayVisibility ? MTLPixelFormatRG16Float : MTLPixelFormatBGRA8Unorm_sRGB);
                color.blendingEnabled = desc.AlphaBlend;
                color.sourceRGBBlendFactor = desc.AlphaBlend ? MTLBlendFactorSourceAlpha : MTLBlendFactorOne;
                color.destinationRGBBlendFactor = desc.AlphaBlend ? MTLBlendFactorOneMinusSourceAlpha : MTLBlendFactorZero;
                color.rgbBlendOperation = MTLBlendOperationAdd;
                color.sourceAlphaBlendFactor = MTLBlendFactorOne;
                color.destinationAlphaBlendFactor = desc.AlphaBlend ? MTLBlendFactorOneMinusSourceAlpha : MTLBlendFactorZero;
                color.alphaBlendOperation = MTLBlendOperationAdd;
                color.writeMask = MTLColorWriteMaskAll;
            }
            if (hasVertices)
            {
                MTLVertexDescriptor* layout = [MTLVertexDescriptor vertexDescriptor];
                layout.attributes[0].format = MTLVertexFormatFloat3;
                layout.attributes[0].offset = offsetof(RhiVertex, Position);
                layout.attributes[0].bufferIndex = 0;
                if (!desc.DepthOnly)
                {
                    layout.attributes[1].format = MTLVertexFormatFloat3;
                    layout.attributes[1].offset = offsetof(RhiVertex, Color);
                    layout.attributes[1].bufferIndex = 0;
                }
                if (desc.UsesVertexNormal)
                {
                    layout.attributes[2].format = MTLVertexFormatFloat3;
                    layout.attributes[2].offset = offsetof(RhiVertex, Normal);
                    layout.attributes[2].bufferIndex = 0;
                }
                layout.layouts[0].stride = sizeof(RhiVertex);
                layout.layouts[0].stepFunction = MTLVertexStepFunctionPerVertex;
                pipeline.vertexDescriptor = layout;
                state->VertexBuffer = geometry ? [geometry->m_state->VertexBuffer retain]
                    : [native newBufferWithBytes:desc.Vertices.data()
                        length:desc.Vertices.size_bytes() options:MTLResourceStorageModeShared];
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

            MTLDepthStencilDescriptor* depth = [[[MTLDepthStencilDescriptor alloc] init] autorelease];
            depth.depthCompareFunction = desc.DepthTest ? MTLCompareFunctionLess : MTLCompareFunctionAlways;
            depth.depthWriteEnabled = desc.DepthTest;
            state->DepthState = [native newDepthStencilStateWithDescriptor:depth];
            if (state->DepthState == nil)
            {
                throw std::runtime_error("Cannot create Metal depth state.");
            }

            m_vertexCount = geometry ? geometry->m_vertexCount : static_cast<uint32_t>(desc.Vertices.size());
            m_samplesTexture = desc.SamplesTexture;
            m_depthOnly = desc.DepthOnly;
            m_samplesDepthMap = desc.SamplesDepthMap;
            m_writesGBuffer = desc.WritesGBuffer;
            m_samplesGBuffer = desc.SamplesGBuffer;
            m_samplesRayScene = desc.SamplesRayScene;
            m_writesRayVisibility = desc.WritesRayVisibility;
            m_samplesRayVisibility = desc.SamplesRayVisibility;
            m_deviceIdentity = device.m_state.get();
            m_state = std::move(state);
        }
    }
}
