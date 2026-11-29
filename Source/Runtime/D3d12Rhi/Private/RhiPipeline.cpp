#include "RhiPipelineState.h"
#include "RhiFrame.h"
#include <cstring>
#include <limits>
#include <format>
#include <stdexcept>
#include <utility>

namespace libe
{
    namespace
    {
        void Check(HRESULT result, const char* operation)
        {
            if (FAILED(result))
            {
                throw std::runtime_error(std::format("{} failed (HRESULT 0x{:x}).",
                    operation, static_cast<unsigned long>(result)));
            }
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
        if (desc.Vertices.size_bytes() > std::numeric_limits<uint32_t>::max() ||
            desc.VertexShader.empty() || desc.PixelShader.empty() != desc.DepthOnly ||
            (desc.DepthOnly && (!desc.DepthTest || desc.AlphaBlend || desc.SamplesTexture || desc.SamplesDepthMap)) ||
            (desc.SamplesTexture && (desc.SamplesDepthMap || desc.SamplesGBuffer)) ||
            (desc.WritesRayVisibility && (!desc.SamplesRayScene || desc.AlphaBlend)) ||
            (desc.SamplesRayVisibility && (!desc.SamplesGBuffer || desc.SamplesDepthMap || desc.SamplesRayScene)) ||
            (desc.WritesGBuffer && (!desc.DepthTest || desc.DepthOnly || desc.AlphaBlend ||
                desc.SamplesTexture || desc.SamplesDepthMap || desc.SamplesGBuffer)) ||
            (desc.SamplesGBuffer && (desc.DepthOnly || desc.DepthTest || hasVertices)) ||
            (desc.SamplesRayScene && (!desc.SamplesGBuffer || desc.SamplesDepthMap || !device.m_state->RayDevice)) ||
            desc.VertexShader.size_bytes() % 4 != 0 || desc.PixelShader.size_bytes() % 4 != 0 ||
            desc.VertexEntryPoint.empty() || (!desc.DepthOnly && desc.PixelEntryPoint.empty()) ||
            desc.VertexEntryPoint.find('\0') != std::string_view::npos ||
            desc.PixelEntryPoint.find('\0') != std::string_view::npos)
        {
            throw std::invalid_argument("Invalid graphics pipeline description.");
        }
        auto* native = device.m_state->Device.Get();
        const D3D12_ROOT_PARAMETER parameter
        {
            .ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS,
            .Constants =
            {
                .ShaderRegister = 0,
                .Num32BitValues = static_cast<UINT>(RhiDrawConstants().size()),
            },
            .ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL,
        };
        const D3D12_DESCRIPTOR_RANGE range
        {
            .RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV,
            .NumDescriptors = ((desc.SamplesDepthMap && desc.SamplesGBuffer) || desc.SamplesRayVisibility) ? 2u : 1u,
            .BaseShaderRegister = desc.SamplesGBuffer && !desc.SamplesDepthMap && !desc.SamplesRayVisibility ? 1u : 0u,
        };
        const D3D12_ROOT_PARAMETER extra = desc.SamplesRayScene ? D3D12_ROOT_PARAMETER
        {
            .ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV,
            .Descriptor =
            {
                .ShaderRegister = 2,
            },
            .ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL,
        } : D3D12_ROOT_PARAMETER
        {
            .ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS,
            .Constants =
            {
                .ShaderRegister = 1,
                .Num32BitValues = 16,
            },
            .ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL,
        };
        const D3D12_ROOT_PARAMETER parameters[]
        {
            parameter,
            {
                .ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE,
                .DescriptorTable =
                {
                    .NumDescriptorRanges = 1,
                    .pDescriptorRanges = &range,
                },
                .ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL,
            },
            extra,
        };
        const D3D12_STATIC_SAMPLER_DESC sampler
        {
            .Filter = D3D12_FILTER_MIN_MAG_MIP_POINT,
            .AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
            .AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
            .AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
            .ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS,
            .MaxLOD = D3D12_FLOAT32_MAX,
            .ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL,
        };
        const D3D12_ROOT_SIGNATURE_DESC rootDesc
        {
            .NumParameters = (desc.SamplesDepthMap || desc.SamplesRayScene) ? 3u : 2u,
            .pParameters = parameters,
            .NumStaticSamplers = 1,
            .pStaticSamplers = &sampler,
            .Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT,
        };
        ComPtr<ID3DBlob> signature;
        ComPtr<ID3DBlob> errors;
        Check(D3D12SerializeRootSignature(&rootDesc, D3D_ROOT_SIGNATURE_VERSION_1,
            &signature, &errors), "Serialize graphics root signature");
        ComPtr<ID3D12RootSignature> root;
        Check(native->CreateRootSignature(0, signature->GetBufferPointer(), signature->GetBufferSize(),
            IID_PPV_ARGS(&root)), "Create graphics root signature");
        const D3D12_INPUT_ELEMENT_DESC elements[]
        {
            {
                "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0,
            },
            {
                "COLOR", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(RhiVertex, Color),
                D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0,
            },
            {
                "NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(RhiVertex, Normal),
                D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0,
            },
        };
        const D3D12_RENDER_TARGET_BLEND_DESC blend
        {
            .BlendEnable = desc.AlphaBlend ? TRUE : FALSE,
            .SrcBlend = desc.AlphaBlend ? D3D12_BLEND_SRC_ALPHA : D3D12_BLEND_ONE,
            .DestBlend = desc.AlphaBlend ? D3D12_BLEND_INV_SRC_ALPHA : D3D12_BLEND_ZERO,
            .BlendOp = D3D12_BLEND_OP_ADD,
            .SrcBlendAlpha = D3D12_BLEND_ONE,
            .DestBlendAlpha = desc.AlphaBlend ? D3D12_BLEND_INV_SRC_ALPHA : D3D12_BLEND_ZERO,
            .BlendOpAlpha = D3D12_BLEND_OP_ADD,
            .RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL,
        };
        const D3D12_GRAPHICS_PIPELINE_STATE_DESC pipelineDesc
        {
            .pRootSignature = root.Get(),
            .VS =
            {
                .pShaderBytecode = desc.VertexShader.data(),
                .BytecodeLength = desc.VertexShader.size_bytes(),
            },
            .PS =
            {
                .pShaderBytecode = desc.PixelShader.data(),
                .BytecodeLength = desc.PixelShader.size_bytes(),
            },
            .BlendState =
            {
                .RenderTarget =
                {
                    blend,
                },
            },
            .SampleMask = UINT_MAX,
            .RasterizerState =
            {
                .FillMode = D3D12_FILL_MODE_SOLID,
                .CullMode = D3D12_CULL_MODE_NONE,
                .DepthClipEnable = TRUE,
            },
            .DepthStencilState =
            {
                .DepthEnable = desc.DepthTest ? TRUE : FALSE,
                .DepthWriteMask = desc.DepthTest ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO,
                .DepthFunc = D3D12_COMPARISON_FUNC_LESS,
            },
            .InputLayout =
            {
                .pInputElementDescs = hasVertices ? elements : nullptr,
                .NumElements = hasVertices ? (desc.DepthOnly ? 1u : (desc.UsesVertexNormal ? 3u : 2u)) : 0u,
            },
            .PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
            .NumRenderTargets = desc.DepthOnly ? 0u : 1u,
            .RTVFormats =
            {
                desc.DepthOnly ? DXGI_FORMAT_UNKNOWN :
                    (desc.WritesGBuffer ? DXGI_FORMAT_R32G32B32A32_FLOAT :
                        (desc.WritesRayVisibility ? DXGI_FORMAT_R16G16_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM_SRGB)),
            },
            .DSVFormat = desc.DepthTest ? DXGI_FORMAT_D32_FLOAT : DXGI_FORMAT_UNKNOWN,
            .SampleDesc =
            {
                .Count = 1,
            },
        };
        ComPtr<ID3D12PipelineState> pipeline;
        Check(native->CreateGraphicsPipelineState(&pipelineDesc, IID_PPV_ARGS(&pipeline)), "Create graphics pipeline");

        auto result = std::make_unique<State>();
        result->Device = device.m_state;
        Check(native->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&result->Fence)), "Create pipeline fence");
        result->Event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (result->Event == nullptr)
        {
            throw std::runtime_error("Cannot create pipeline fence event.");
        }
        result->RootSignature = std::move(root);
        result->Pipeline = std::move(pipeline);
        result->DepthTest = desc.DepthTest;
        if (geometry)
        {
            result->VertexBuffer = geometry->m_state->VertexBuffer;
            result->VertexView = geometry->m_state->VertexView;
        }
        else if (hasVertices)
        {
            ComPtr<ID3D12Resource> buffer;
            const D3D12_HEAP_PROPERTIES heap
            {
                .Type = D3D12_HEAP_TYPE_UPLOAD,
            };
            const D3D12_RESOURCE_DESC bufferDesc
            {
                .Dimension = D3D12_RESOURCE_DIMENSION_BUFFER,
                .Width = desc.Vertices.size_bytes(),
                .Height = 1,
                .DepthOrArraySize = 1,
                .MipLevels = 1,
                .SampleDesc =
                {
                    .Count = 1,
                },
                .Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR,
            };

            Check(native->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &bufferDesc,
                D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&buffer)), "Create vertex buffer");
            void* mapped = nullptr;
            const D3D12_RANGE readRange
            {
                0, 0,
            };
            Check(buffer->Map(0, &readRange, &mapped), "Map vertex buffer");
            std::memcpy(mapped, desc.Vertices.data(), desc.Vertices.size_bytes());
            buffer->Unmap(0, nullptr);
            result->VertexView = D3D12_VERTEX_BUFFER_VIEW
            {
                .BufferLocation = buffer->GetGPUVirtualAddress(),
                .SizeInBytes = static_cast<UINT>(desc.Vertices.size_bytes()),
                .StrideInBytes = sizeof(RhiVertex),
            };
            result->VertexBuffer = std::move(buffer);
        }
        m_samplesTexture = desc.SamplesTexture;
        m_depthOnly = desc.DepthOnly;
        m_samplesDepthMap = desc.SamplesDepthMap;
        m_writesGBuffer = desc.WritesGBuffer;
        m_samplesGBuffer = desc.SamplesGBuffer;
        m_samplesRayScene = desc.SamplesRayScene;
        m_writesRayVisibility = desc.WritesRayVisibility;
        m_samplesRayVisibility = desc.SamplesRayVisibility;
        m_deviceIdentity = device.m_state.get();
        m_vertexCount = geometry ? geometry->m_vertexCount : static_cast<uint32_t>(desc.Vertices.size());
        m_state = std::move(result);
    }

}
