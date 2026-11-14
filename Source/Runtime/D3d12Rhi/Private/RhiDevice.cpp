#include "RhiDeviceState.h"

#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace libe
{
    namespace
    {
        using Microsoft::WRL::ComPtr;

        void Check(HRESULT result, const char* operation)
        {
            if (FAILED(result))
            {
                std::ostringstream message;
                message << operation << " failed (HRESULT 0x" << std::hex << static_cast<unsigned long>(result) << ").";
                throw std::runtime_error(message.str());
            }
        }

        std::string AdapterName(const wchar_t* name)
        {
            const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, name, -1, nullptr, 0, nullptr, nullptr);
            if (size == 0)
            {
                throw std::runtime_error("Cannot encode DXGI adapter name as UTF-8.");
            }

            std::string result(static_cast<size_t>(size), '\0');
            if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, name, -1, result.data(), size, nullptr, nullptr) == 0)
            {
                throw std::runtime_error("Cannot encode DXGI adapter name as UTF-8.");
            }

            result.pop_back();
            return result;
        }
    }

    RhiDevice::RhiDevice() noexcept = default;
    RhiDevice::~RhiDevice() noexcept = default;

    void RhiDevice::Initialize(const WindowSurface& surface)
    {
        if (IsInitialized())
        {
            throw std::logic_error("RHI device is already initialized.");
        }

#if defined(_DEBUG)
        ComPtr<ID3D12Debug> debug;
        if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))))
        {
            debug->EnableDebugLayer();
        }
#endif

        if (surface.m_system != WindowSystem::Unknown &&
            (surface.m_system != WindowSystem::Win32 || surface.m_window == 0))
        {
            throw std::invalid_argument("Direct3D 12 requires a Win32 window surface.");
        }

        auto state = std::make_unique<State>();
        state->m_surface = surface;
        Check(CreateDXGIFactory2(0, IID_PPV_ARGS(&state->m_factory)), "CreateDXGIFactory2");
        for (UINT index = 0; ; ++index)
        {
            ComPtr<IDXGIAdapter1> adapter;
            const auto result = state->m_factory->EnumAdapterByGpuPreference(index,
                DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter));
            if (result == DXGI_ERROR_NOT_FOUND)
            {
                break;
            }

            Check(result, "EnumAdapterByGpuPreference");
            DXGI_ADAPTER_DESC1 desc;
            Check(adapter->GetDesc1(&desc), "GetDesc1");
            if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0)
            {
                continue;
            }

            if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&state->m_device))))
            {
                state->m_adapter = std::move(adapter);
                break;
            }
        }

        // Keep a software fallback explicit in the reported device information.
        if (!state->m_device)
        {
            Check(state->m_factory->EnumWarpAdapter(IID_PPV_ARGS(&state->m_adapter)), "EnumWarpAdapter");
            Check(D3D12CreateDevice(state->m_adapter.Get(), D3D_FEATURE_LEVEL_11_0,
                IID_PPV_ARGS(&state->m_device)), "D3D12CreateDevice (WARP)");
        }

        D3D12_COMMAND_QUEUE_DESC queueDesc
        {
        };
        queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        Check(state->m_device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&state->m_graphicsQueue)), "CreateCommandQueue");
        DXGI_ADAPTER_DESC1 desc;
        Check(state->m_adapter->GetDesc1(&desc), "GetDesc1");
        m_info = RhiDeviceInfo
        {
            .m_api = GraphicsApi::Direct3D12,
            .m_adapterName = AdapterName(desc.Description),
            .m_isSoftwareAdapter = (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0,
        };
        m_state = std::move(state);
    }

    void RhiDevice::Shutdown() noexcept
    {
        // All swapchains must be shut down before their device.
        m_state.reset();
    }
}
