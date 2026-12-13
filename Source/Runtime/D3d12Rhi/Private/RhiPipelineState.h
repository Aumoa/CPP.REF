#pragma once

#include "RhiPipeline.h"
#include "RhiDeviceState.h"

namespace libe
{
    using Microsoft::WRL::ComPtr;

    namespace d3d12
    {
        constexpr auto kSkinnedVertexReadState = D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER |
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_COPY_SOURCE;
        constexpr UINT kGeometrySrv = 0;
        constexpr UINT kVisibilitySrv = 1;
        constexpr UINT kGeometryWithVisibilitySrv = 2;
        constexpr UINT kReflectionSrv = 3;
        constexpr UINT kAmbientOcclusionSrv = 4;
        constexpr UINT kTransparencySrv = 5;
        constexpr UINT kShadowRefinementSrv = 6;
        constexpr std::array kEffectSrvs
        {
            kVisibilitySrv, kAmbientOcclusionSrv, kReflectionSrv, kTransparencySrv, kShadowRefinementSrv,
        };
        constexpr UINT kDispatchTable = kShadowRefinementSrv + 1; // One G-buffer SRV and one output UAV per effect.
        constexpr UINT kShadowMapSrv = kDispatchTable + 2 * kLightingEffectCount;
        constexpr UINT kRayBaseColorSrv = kShadowMapSrv + 1;
        constexpr UINT kRaySceneColorSrv = kRayBaseColorSrv + 1;
        constexpr UINT kFrameDescriptorCount = kRaySceneColorSrv + 1;
        constexpr UINT64 kShaderTableStride = D3D12_RAYTRACING_SHADER_TABLE_BYTE_ALIGNMENT;

        constexpr DXGI_FORMAT LightingEffectFormat(RhiLightingEffect effect) noexcept
        {
            if (effect == RhiLightingEffect::ShadowRefinement)
            {
                return DXGI_FORMAT_R16_FLOAT;
            }
            return effect >= RhiLightingEffect::Reflection
                ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R16G16_FLOAT;
        }
    }

    struct RhiPipeline::State
    {
        std::shared_ptr<RhiDevice::State> Device;
        ComPtr<ID3D12Fence> Fence;
        HANDLE Event = nullptr;

        ~State() noexcept
        {
            if (Fence && Event != nullptr && Device && Device->GraphicsQueue &&
                SUCCEEDED(Device->GraphicsQueue->Signal(Fence.Get(), 1)))
            {
                if (SUCCEEDED(Fence->SetEventOnCompletion(1, Event)))
                {
                    WaitForSingleObject(Event, INFINITE);
                }
                else
                {
                    while (Fence->GetCompletedValue() < 1)
                    {
                        Sleep(1);
                    }
                }
            }
            if (Event != nullptr)
            {
                CloseHandle(Event);
            }
        }

        void InitializeFence();
        void InitializeRayDispatch(std::span<const std::byte> library, std::string_view entryPoint);
        void InitializeSkinning(const RhiSkinningDesc& desc);
        void InitializeDeformation(std::span<const std::byte> shader);
        std::vector<uint32_t> DynamicLinks;

        ComPtr<ID3D12RootSignature> RootSignature;
        UINT MaterialRootIndex = UINT_MAX;
        ComPtr<ID3D12StateObject> RayPipeline;
        ComPtr<ID3D12Resource> ShaderTable;
        ComPtr<ID3D12PipelineState> Pipeline;
        ComPtr<ID3D12DescriptorHeap> TextureHeap;
        ComPtr<ID3D12Resource> VertexBuffer;
        ComPtr<ID3D12RootSignature> DeformationRoot;
        ComPtr<ID3D12PipelineState> DeformationPipeline;
        ComPtr<ID3D12Resource> SkinVertices;
        ComPtr<ID3D12Resource> SkinSourceUpload;
        ComPtr<ID3D12Resource> SkinPalette;
        uint64_t SkinRevision = 0;
        ComPtr<ID3D12Resource> RayGeometry;
        ComPtr<ID3D12Resource> RayUpdateScratch;
        bool RayGeometryDirty = false;
        bool DepthTest = false;
        D3D12_VERTEX_BUFFER_VIEW VertexView
        {
        };
    };

}
