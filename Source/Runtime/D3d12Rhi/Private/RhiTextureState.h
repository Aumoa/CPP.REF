#pragma once
#include "RhiTexture.h"
#include "RhiDeviceState.h"
namespace libe
{
    struct RhiTexture::State
    {
        std::shared_ptr<RhiDevice::State> Device;
        uint32_t Width = 0;
        uint32_t Height = 0;
        uint32_t PixelBytes = 4;
        void Upload(const RhiTextureRegion& region, bool initial);
        Microsoft::WRL::ComPtr<ID3D12Resource> Texture;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> Heap;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> Rtv;
    };

}
