#pragma once

#include "RhiPipeline.h"
#include "RhiDeviceState.h"

namespace libe
{
    using Microsoft::WRL::ComPtr;

    namespace d3d12
    {
        constexpr UINT kGeometrySrv = 0;
        constexpr UINT kVisibilitySrv = 1;
        constexpr UINT kGeometryWithVisibilitySrv = 2;
        constexpr UINT kReflectionSrv = 3;
        constexpr UINT kAmbientOcclusionSrv = 4;
        constexpr UINT kDispatchTable = 5; // One G-buffer SRV and one output UAV per effect.
        constexpr UINT kShadowMapSrv = kDispatchTable + 2 * kLightingEffectCount;
        constexpr UINT kFrameDescriptorCount = kShadowMapSrv + 1;
        constexpr UINT64 kShaderTableStride = D3D12_RAYTRACING_SHADER_TABLE_BYTE_ALIGNMENT;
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

        ComPtr<ID3D12RootSignature> RootSignature;
        ComPtr<ID3D12StateObject> RayPipeline;
        ComPtr<ID3D12Resource> ShaderTable;
        ComPtr<ID3D12PipelineState> Pipeline;
        ComPtr<ID3D12DescriptorHeap> TextureHeap;
        ComPtr<ID3D12Resource> VertexBuffer;
        ComPtr<ID3D12Resource> RayGeometry;
        ComPtr<ID3D12Resource> RayUpdateScratch;
        bool RayGeometryDirty = false;
        bool DepthTest = false;
        D3D12_VERTEX_BUFFER_VIEW VertexView
        {
        };
    };

}
