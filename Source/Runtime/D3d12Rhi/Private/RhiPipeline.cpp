#include "RhiPipelineState.h"
#include "BuildConfig.h"
#include "RhiFrame.h"
#include "RhiPreparationTimer.h"
#include "RhiTextureState.h"
#include <algorithm>
#include <cstring>
#include <format>
#include <stdexcept>
#include <string>
#include <utility>
#include <unordered_map>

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

    void RhiPipeline::State::InitializeRayDispatch(std::span<const std::byte> library, std::string_view entryPoint)
    {
        const D3D12_DESCRIPTOR_RANGE ranges[]
        {
            {
                .RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV,
                .NumDescriptors = 1,
                .BaseShaderRegister = 1,
                .OffsetInDescriptorsFromTableStart = 0,
            },
            {
                .RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV,
                .NumDescriptors = 1,
                .OffsetInDescriptorsFromTableStart = 1,
            },
            {
                .RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV,
                .NumDescriptors = 1,
                .BaseShaderRegister = 0,
            },
            {
                .RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV,
                .NumDescriptors = 1,
                .BaseShaderRegister = 8,
                .OffsetInDescriptorsFromTableStart = 1,
            },
        };
        const D3D12_ROOT_PARAMETER parameters[]
        {
            {
                .ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS,
                .Constants =
                {
                    .Num32BitValues = static_cast<UINT>(RhiDrawConstants().size()),
                },
            },
            {
                .ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE,
                .DescriptorTable =
                {
                    .NumDescriptorRanges = 2,
                    .pDescriptorRanges = ranges,
                },
            },
            {
                .ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV,
                .Descriptor =
                {
                    .ShaderRegister = 2,
                },
            },
            {
                .ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV,
                .Descriptor =
                {
                    .ShaderRegister = 3,
                },
            },
            {
                .ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE,
                .DescriptorTable =
                {
                    .NumDescriptorRanges = 2,
                    .pDescriptorRanges = &ranges[2],
                },
            },
            {
                .ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV,
                .Descriptor = {.ShaderRegister = 9},
            },
        };
        const D3D12_ROOT_SIGNATURE_DESC rootDesc
        {
            .NumParameters = static_cast<UINT>(std::size(parameters)),
            .pParameters = parameters,
        };
        ComPtr<ID3DBlob> signature;
        Check(D3D12SerializeRootSignature(&rootDesc, D3D_ROOT_SIGNATURE_VERSION_1, &signature, nullptr),
            "Serialize DXR global root signature");
        Check(Device->Device->CreateRootSignature(0, signature->GetBufferPointer(), signature->GetBufferSize(),
            IID_PPV_ARGS(&RootSignature)), "Create DXR global root signature");

        const std::wstring raygen(entryPoint.begin(), entryPoint.end());
        constexpr wchar_t kMiss[] = L"RayMiss";
        constexpr wchar_t kHitGroup[] = L"OpaqueTriangle";
        const D3D12_DXIL_LIBRARY_DESC shaderLibrary
        {
            .DXILLibrary =
            {
                .pShaderBytecode = library.data(),
                .BytecodeLength = library.size_bytes(),
            },
        };
        const D3D12_HIT_GROUP_DESC hitGroup
        {
            .HitGroupExport = kHitGroup,
            .Type = D3D12_HIT_GROUP_TYPE_TRIANGLES,
#if LIBE_WITH_TOON_RENDERING
            .AnyHitShaderImport = L"RayFaceShadowAnyHit",
#endif
            .ClosestHitShaderImport = L"RayClosestHit",
        };
        const D3D12_RAYTRACING_SHADER_CONFIG shaderConfig
        {
            .MaxPayloadSizeInBytes = 20, // RayHit in StaticMesh.hlsl.
            .MaxAttributeSizeInBytes = 2 * sizeof(float), // Triangle barycentrics.
        };
        const D3D12_GLOBAL_ROOT_SIGNATURE globalRoot
        {
            .pGlobalRootSignature = RootSignature.Get(),
        };
        const D3D12_RAYTRACING_PIPELINE_CONFIG pipelineConfig
        {
            // Reflection hits return to raygen before secondary shadow rays are dispatched.
            .MaxTraceRecursionDepth = 1,
        };
        const D3D12_STATE_SUBOBJECT subobjects[]
        {
            {
                D3D12_STATE_SUBOBJECT_TYPE_DXIL_LIBRARY, &shaderLibrary,
            },
            {
                D3D12_STATE_SUBOBJECT_TYPE_HIT_GROUP, &hitGroup,
            },
            {
                D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_SHADER_CONFIG, &shaderConfig,
            },
            {
                D3D12_STATE_SUBOBJECT_TYPE_GLOBAL_ROOT_SIGNATURE, &globalRoot,
            },
            {
                D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_PIPELINE_CONFIG, &pipelineConfig,
            },
        };
        const D3D12_STATE_OBJECT_DESC stateDesc
        {
            .Type = D3D12_STATE_OBJECT_TYPE_RAYTRACING_PIPELINE,
            .NumSubobjects = static_cast<UINT>(std::size(subobjects)),
            .pSubobjects = subobjects,
        };
        Check(Device->RayDevice->CreateStateObject(&stateDesc, IID_PPV_ARGS(&RayPipeline)), "Create DXR pipeline");

        ComPtr<ID3D12StateObjectProperties> properties;
        Check(RayPipeline.As(&properties), "Get DXR state object properties");
        // Each table has one record and must begin at a table-aligned address.
        const std::array<const wchar_t*, 3> exports
        {
            raygen.c_str(), kMiss, kHitGroup,
        };
        std::array<std::byte, exports.size() * d3d12::kShaderTableStride> records
        {
        };
        for (std::size_t index = 0; index < exports.size(); ++index)
        {
            const auto* identifier = properties->GetShaderIdentifier(exports[index]);
            if (identifier == nullptr)
            {
                throw std::runtime_error("Missing DXR shader identifier.");
            }
            std::memcpy(records.data() + index * d3d12::kShaderTableStride, identifier,
                D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES);
        }

        const D3D12_HEAP_PROPERTIES heap
        {
            .Type = D3D12_HEAP_TYPE_UPLOAD,
        };
        const D3D12_RESOURCE_DESC tableDesc
        {
            .Dimension = D3D12_RESOURCE_DIMENSION_BUFFER,
            .Width = records.size(),
            .Height = 1,
            .DepthOrArraySize = 1,
            .MipLevels = 1,
            .SampleDesc =
            {
                .Count = 1,
            },
            .Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR,
        };
        Check(Device->Device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &tableDesc,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&ShaderTable)), "Create DXR shader table");
        const D3D12_RANGE noReads
        {
        };
        void* mapped = nullptr;
        Check(ShaderTable->Map(0, &noReads, &mapped), "Map DXR shader table");
        std::memcpy(mapped, records.data(), records.size());
        ShaderTable->Unmap(0, nullptr);
    }

    RhiPipeline::RhiPipeline() noexcept = default;
    RhiPipeline::~RhiPipeline() noexcept
    {
        if (auto* stats = detail::PreparationCapture::Current(); stats && m_state)
        {
            const detail::PreparationTimer release(&RhiRenderPreparation::PipelineReleaseMs);
            ++stats->PipelinesReleased;
            // A surface pipeline can share a vertex buffer with its geometry source.
            if (m_state->VertexBuffer)
            {
                const detail::PreparationTimer buffers(&RhiRenderPreparation::BufferReleaseMs);
                stats->BufferReferencesReleased += 1u + (m_state->SkinVertices ? 1u : 0u) +
                    (m_state->SkinSourceUpload ? 1u : 0u);
                m_state->SkinSourceUpload.Reset();
                m_state->SkinVertices.Reset();
                m_state->VertexBuffer.Reset();
            }
            m_state.reset();
        }
    }

    void RhiPipeline::Initialize(RhiDevice& device, const RhiPipelineDesc& desc)
    {
        const detail::PreparationTimer creation(&RhiRenderPreparation::PipelineCreateMs);
        if (auto* stats = detail::PreparationCapture::Current())
        {
            ++stats->PipelinesCreated;
        }
        ValidateDescription(device, desc);

        if (desc.VertexShader.size_bytes() % sizeof(uint32_t) != 0 ||
            desc.PixelShader.size_bytes() % sizeof(uint32_t) != 0 ||
            desc.RayTracingLibrary.size_bytes() % sizeof(uint32_t) != 0)
        {
            throw std::invalid_argument("DXIL shader byte counts must be a multiple of four.");
        }

        if (!desc.RayTracingLibrary.empty())
        {
            auto result = std::make_unique<State>();
            result->Device = device.m_state;
            result->InitializeRayDispatch(desc.RayTracingLibrary, desc.RayEntryPoint);
            SetDrawContract(device, desc);
            m_state = std::move(result);
            return;
        }

        const auto& geometry = desc.GeometrySource;
        const bool hasVertices = geometry || !desc.Vertices.empty() || !desc.Skinning.Vertices.empty() ||
            desc.DynamicVertexCount != 0;
        auto* native = device.m_state->Device.Get();
        const D3D12_ROOT_PARAMETER parameter
        {
            .ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS,
            .Constants =
            {
                .ShaderRegister = 0,
                .Num32BitValues = desc.SamplesRayScene && desc.WritesHdrSceneColor
                    ? kRaySurfaceConstantBytes / 4u : static_cast<UINT>(RhiDrawConstants().size()),
            },
            .ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL,
        };
        const auto immutableTextureCount = static_cast<UINT>(std::ranges::count_if(desc.Textures, [](const auto& texture)
        {
            return texture != nullptr;
        }));
        const auto colorTextureCount = immutableTextureCount + static_cast<UINT>(desc.SamplesTexture && !desc.SamplesRayScene);
        const auto sceneTextureCount = colorTextureCount + static_cast<UINT>(desc.SamplesGBuffer);
        const bool samplesRayColor = desc.SamplesRayScene && desc.SamplesTexture;
        const D3D12_DESCRIPTOR_RANGE ranges[]
        {
            {
                .RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV,
                .NumDescriptors = desc.SamplesVisibility ? 2u : std::max(sceneTextureCount, 1u),
                .BaseShaderRegister = desc.SamplesGBuffer && colorTextureCount == 0 && !desc.SamplesVisibility ? 1u : 0u,
                .OffsetInDescriptorsFromTableStart = desc.SamplesVisibility ? d3d12::kVisibilitySrv : 0u,
            },
            {
                .RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV,
                .NumDescriptors = 1,
                .BaseShaderRegister = 4,
                .OffsetInDescriptorsFromTableStart = d3d12::kReflectionSrv,
            },
            {
                .RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV,
                .NumDescriptors = 1,
                .BaseShaderRegister = 5,
                .OffsetInDescriptorsFromTableStart = d3d12::kAmbientOcclusionSrv,
            },
            {
                .RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV,
                .NumDescriptors = 1,
                .BaseShaderRegister = desc.SamplesShadowRefinement ? 7u : 6u,
                .OffsetInDescriptorsFromTableStart = desc.SamplesShadowRefinement
                    ? d3d12::kShadowRefinementSrv : d3d12::kShadowMapSrv,
            },
            {
                .RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV,
                .NumDescriptors = 1,
                .BaseShaderRegister = 0,
            },
            {
                .RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV,
                .NumDescriptors = 1,
                .BaseShaderRegister = 8,
                .OffsetInDescriptorsFromTableStart = 1,
            },
        };
        const D3D12_ROOT_PARAMETER parameters[]
        {
            parameter,
            {
                .ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE,
                .DescriptorTable =
                {
                    .NumDescriptorRanges = (desc.SamplesDepthMap || desc.SamplesShadowRefinement)
                        ? 4u : desc.SamplesVisibility ? 3u : 1u,
                    .pDescriptorRanges = ranges,
                },
                .ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL,
            },
            {
                .ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV,
                .Descriptor =
                {
                    .ShaderRegister = 2,
                },
                .ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL,
            },
            {
                .ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV,
                .Descriptor =
                {
                    .ShaderRegister = 3,
                },
                .ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL,
            },
            {
                .ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE,
                .DescriptorTable =
                {
                    .NumDescriptorRanges = desc.WritesHdrSceneColor ||
                        desc.LightingEffect == RhiLightingEffect::Transparency ? 2u : 1u,
                    .pDescriptorRanges = &ranges[4],
                },
                .ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL,
            },
        };
        const D3D12_STATIC_SAMPLER_DESC sampler
        {
            .Filter = desc.Textures[0] ? D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT : D3D12_FILTER_MIN_MAG_MIP_POINT,
            .AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
            .AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
            .AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
            .ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS,
            .MaxLOD = D3D12_FLOAT32_MAX,
            .ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL,
        };
        const UINT baseParameterCount = samplesRayColor ? 5u : (desc.SamplesRayScene ? 4u : 2u);
        const bool usesMaterials = desc.UsesSurfaceMaterials || desc.SamplesRayScene;
        std::vector<D3D12_ROOT_PARAMETER> rootParameters(parameters, parameters + baseParameterCount);
        if (usesMaterials)
        {
            rootParameters.push_back(D3D12_ROOT_PARAMETER
            {
                .ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV,
                .Descriptor = {.ShaderRegister = 9},
                .ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL,
            });
        }
        const D3D12_ROOT_SIGNATURE_DESC rootDesc
        {
            .NumParameters = static_cast<UINT>(rootParameters.size()),
            .pParameters = rootParameters.data(),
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
        const auto textureFormat = desc.TextureFormat == RhiTextureFormat::R16Float ? DXGI_FORMAT_R16_FLOAT
            : desc.TextureFormat == RhiTextureFormat::R32Float ? DXGI_FORMAT_R32_FLOAT
            : desc.TextureFormat == RhiTextureFormat::Rgba16Float ? DXGI_FORMAT_R16G16B16A16_FLOAT
            : desc.TextureFormat == RhiTextureFormat::Rgba8Srgb ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB
            : DXGI_FORMAT_R8G8B8A8_UNORM;
        const auto colorFormat = desc.WritesTexture ? textureFormat
            : desc.DepthOnly ? DXGI_FORMAT_UNKNOWN
            : desc.WritesGBuffer ? DXGI_FORMAT_R32G32B32A32_FLOAT
            : desc.LightingEffect != RhiLightingEffect::None ? d3d12::LightingEffectFormat(desc.LightingEffect)
            : desc.WritesHdrSceneColor ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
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
                colorFormat,
            },
            .DSVFormat = desc.DepthTest ? DXGI_FORMAT_D32_FLOAT : DXGI_FORMAT_UNKNOWN,
            .SampleDesc =
            {
                .Count = 1,
            },
        };
        ComPtr<ID3D12PipelineState> pipeline;
        {
            const detail::PreparationTimer pso(&RhiRenderPreparation::GraphicsPsoMs);
            Check(native->CreateGraphicsPipelineState(&pipelineDesc, IID_PPV_ARGS(&pipeline)), "Create graphics pipeline");
        }

        auto result = std::make_unique<State>();
        result->Device = device.m_state;
        result->RootSignature = std::move(root);
        result->MaterialRootIndex = usesMaterials ? baseParameterCount : UINT_MAX;
        result->Pipeline = std::move(pipeline);
        result->DepthTest = desc.DepthTest;
        if (desc.Textures[0] && !desc.SamplesGBuffer)
        {
            const D3D12_DESCRIPTOR_HEAP_DESC heap
            {
                .Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,
                .NumDescriptors = immutableTextureCount,
                .Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,
            };
            Check(native->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&result->TextureHeap)), "Create pipeline texture table");
            auto destination = result->TextureHeap->GetCPUDescriptorHandleForHeapStart();
            const auto stride = native->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            for (const auto& texture : desc.Textures)
            {
                if (texture)
                {
                    native->CreateShaderResourceView(texture->m_state->Texture.Get(), nullptr, destination);
                    destination.ptr += stride;
                }
            }
        }
        if (geometry)
        {
            result->VertexBuffer = geometry->m_state->VertexBuffer;
            result->VertexView = geometry->m_state->VertexView;
        }
        else if (!desc.Skinning.Vertices.empty())
        {
            result->InitializeSkinning(desc.Skinning);
        }
        else if (hasVertices)
        {
            const bool dynamic = desc.DynamicVertexCount != 0;
            const bool compute = !desc.DynamicShader.empty();
            if (compute)
            {
                // Prepend in reverse to preserve triangle order, including UV splits.
                result->InitializeDeformation(desc.DynamicShader);
                result->DynamicLinks.resize(desc.DynamicVertexCount);
                m_dynamicHeads.assign(desc.DynamicVertexCount, false);
                std::unordered_map<uint32_t, uint32_t> heads;
                for (uint32_t i = desc.DynamicVertexCount; i-- > 0;)
                {
                    auto [head, inserted] = heads.try_emplace(desc.DynamicCornerIds[i], UINT32_MAX);
                    result->DynamicLinks[i] = std::exchange(head->second, i);
                }
                for (const auto& entry : heads)
                {
                    m_dynamicHeads[entry.second] = true;
                }
            }
            const auto bytes = dynamic ? desc.DynamicVertexCount * sizeof(RhiVertex) : desc.Vertices.size_bytes();
            ComPtr<ID3D12Resource> buffer;
            const D3D12_HEAP_PROPERTIES heap
            {
                .Type = dynamic ? D3D12_HEAP_TYPE_DEFAULT : D3D12_HEAP_TYPE_UPLOAD,
            };
            const D3D12_RESOURCE_DESC bufferDesc
            {
                .Dimension = D3D12_RESOURCE_DIMENSION_BUFFER,
                // The ray table consumes packed float4 normals from the tail.
                .Width = bytes + desc.DynamicVertexCount * sizeof(RhiRaySurfaceRow) +
                    result->DynamicLinks.size() * sizeof(uint32_t),
                .Height = 1,
                .DepthOrArraySize = 1,
                .MipLevels = 1,
                .SampleDesc =
                {
                    .Count = 1,
                },
                .Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR,
                .Flags = compute ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS : D3D12_RESOURCE_FLAG_NONE,
            };

            const detail::PreparationTimer allocation(&RhiRenderPreparation::BufferCreateMs);
            if (auto* stats = detail::PreparationCapture::Current())
            {
                ++stats->BuffersCreated;
                stats->BufferBytes += bufferDesc.Width;
            }
            Check(native->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &bufferDesc,
                dynamic ? d3d12::kSkinnedVertexReadState : D3D12_RESOURCE_STATE_GENERIC_READ,
                nullptr, IID_PPV_ARGS(&buffer)), "Create vertex buffer");
            if (!dynamic)
            {
                void* mapped = nullptr;
                const D3D12_RANGE readRange
                {
                };
                Check(buffer->Map(0, &readRange, &mapped), "Map vertex buffer");
                std::memcpy(mapped, desc.Vertices.data(), bytes);
                buffer->Unmap(0, nullptr);
            }
            result->VertexView = D3D12_VERTEX_BUFFER_VIEW
            {
                .BufferLocation = buffer->GetGPUVirtualAddress(),
                .SizeInBytes = static_cast<UINT>(bytes),
                .StrideInBytes = sizeof(RhiVertex),
            };
            result->VertexBuffer = std::move(buffer);
        }
        SetDrawContract(device, desc);
        m_state = std::move(result);
    }

    void RhiPipeline::State::InitializeSkinning(const RhiSkinningDesc& skin)
    {
        static_assert(sizeof(RhiVertex) == 36 && sizeof(RhiSkinVertex) == 64);
        auto* device = Device->Device.Get();
        const auto createBuffer = [device](uint64_t bytes, D3D12_HEAP_TYPE type, D3D12_RESOURCE_STATES state,
            D3D12_RESOURCE_FLAGS flags)
        {
            const D3D12_HEAP_PROPERTIES heap
            {
                .Type = type,
            };
            const D3D12_RESOURCE_DESC desc
            {
                .Dimension = D3D12_RESOURCE_DIMENSION_BUFFER,
                .Width = bytes,
                .Height = 1,
                .DepthOrArraySize = 1,
                .MipLevels = 1,
                .SampleDesc =
                {
                    .Count = 1,
                },
                .Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR,
                .Flags = flags,
            };
            ComPtr<ID3D12Resource> buffer;
            const detail::PreparationTimer allocation(&RhiRenderPreparation::BufferCreateMs);
            if (auto* stats = detail::PreparationCapture::Current())
            {
                ++stats->BuffersCreated;
                stats->BufferBytes += bytes;
            }
            Check(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, state,
                nullptr, IID_PPV_ARGS(&buffer)), "Create skinning buffer");
            return buffer;
        };

        SkinVertices = createBuffer(skin.Vertices.size_bytes(), D3D12_HEAP_TYPE_DEFAULT,
            D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_FLAG_NONE);
        SkinSourceUpload = createBuffer(skin.Vertices.size_bytes(), D3D12_HEAP_TYPE_UPLOAD,
            D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_RESOURCE_FLAG_NONE);
        VertexBuffer = createBuffer(skin.Vertices.size() * (sizeof(RhiVertex) + sizeof(RhiRaySurfaceRow)),
            D3D12_HEAP_TYPE_DEFAULT, d3d12::kSkinnedVertexReadState, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
        VertexView =
        {
            .BufferLocation = VertexBuffer->GetGPUVirtualAddress(),
            .SizeInBytes = static_cast<UINT>(skin.Vertices.size() * sizeof(RhiVertex)),
            .StrideInBytes = sizeof(RhiVertex),
        };
        const D3D12_RANGE readRange
        {
        };
        void* mapped = nullptr;
        Check(SkinSourceUpload->Map(0, &readRange, &mapped), "Map skinning source");
        std::memcpy(mapped, skin.Vertices.data(), skin.Vertices.size_bytes());
        SkinSourceUpload->Unmap(0, nullptr);
        InitializeDeformation(skin.Shader);
    }

    void RhiPipeline::State::InitializeDeformation(std::span<const std::byte> shader)
    {
        auto* device = Device->Device.Get();

        const D3D12_ROOT_PARAMETER parameters[]
        {
            {
                .ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS,
                .Constants =
                {
                    .ShaderRegister = 0,
                    .Num32BitValues = 4,
                },
            },
            {
                .ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV,
                .Descriptor =
                {
                    .ShaderRegister = 0,
                },
            },
            {
                .ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV,
                .Descriptor =
                {
                    .ShaderRegister = 2,
                },
            },
            {
                .ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV,
                .Descriptor =
                {
                    .ShaderRegister = 0,
                },
            },
            {
                .ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV,
                .Descriptor = {.ShaderRegister = 9},
            },
        };
        const D3D12_ROOT_SIGNATURE_DESC root
        {
            .NumParameters = static_cast<UINT>(std::size(parameters)),
            .pParameters = parameters,
        };
        ComPtr<ID3DBlob> serialized;
        ComPtr<ID3DBlob> diagnostic;
        Check(D3D12SerializeRootSignature(&root, D3D_ROOT_SIGNATURE_VERSION_1, &serialized, &diagnostic),
            "Serialize deformation root signature");
        Check(device->CreateRootSignature(0, serialized->GetBufferPointer(), serialized->GetBufferSize(),
            IID_PPV_ARGS(&DeformationRoot)), "Create deformation root signature");
        const D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline
        {
            .pRootSignature = DeformationRoot.Get(),
            .CS =
            {
                .pShaderBytecode = shader.data(),
                .BytecodeLength = shader.size_bytes(),
            },
        };
        const detail::PreparationTimer pso(&RhiRenderPreparation::ComputePsoMs);
        Check(device->CreateComputePipelineState(&pipeline, IID_PPV_ARGS(&DeformationPipeline)), "Create deformation pipeline");
    }
}
