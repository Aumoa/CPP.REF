#pragma once
#include "RhiTexture.h"
#include "RhiDeviceState.h"
namespace libe
{
    struct RhiTexture::State
    {
        std::shared_ptr<RhiDevice::State> Device;
        Microsoft::WRL::ComPtr<ID3D12Resource> Texture;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> Heap;
    };

}
