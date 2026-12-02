#pragma once

#include "RhiDevice.h"
#pragma push_macro("TEXT")
#undef TEXT
#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#pragma pop_macro("TEXT")

namespace libe
{
    struct RhiDevice::State
    {
        WindowSurface Surface;
        Microsoft::WRL::ComPtr<IDXGIFactory6> Factory;
        Microsoft::WRL::ComPtr<IDXGIAdapter1> Adapter;
        Microsoft::WRL::ComPtr<ID3D12Device> Device;
        Microsoft::WRL::ComPtr<ID3D12Device5> RayDevice;
        Microsoft::WRL::ComPtr<ID3D12CommandQueue> GraphicsQueue;
    };
}
