#pragma once

#include "RhiPipeline.h"
#include "RhiDeviceState.h"

namespace libe
{
    using Microsoft::WRL::ComPtr;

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

        ComPtr<ID3D12RootSignature> RootSignature;
        ComPtr<ID3D12PipelineState> Pipeline;
        ComPtr<ID3D12Resource> VertexBuffer;
        ComPtr<ID3D12Resource> RayGeometry;
        bool DepthTest = false;
        D3D12_VERTEX_BUFFER_VIEW VertexView
        {
        };
    };

}
