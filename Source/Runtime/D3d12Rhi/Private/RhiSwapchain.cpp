#include <RhiSwapchain.h>
#include "RhiDeviceState.h"

#include <array>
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
    }

    struct RhiSwapchain::State
    {
        RhiDevice::State* Device = nullptr;
        ComPtr<IDXGISwapChain3> Swapchain;
        ComPtr<ID3D12DescriptorHeap> RtvHeap;
        std::array<ComPtr<ID3D12Resource>, 2> Buffers;
        ComPtr<ID3D12CommandAllocator> Allocator;
        ComPtr<ID3D12GraphicsCommandList> Commands;
        ComPtr<ID3D12Fence> Fence;
        HANDLE Event = nullptr;
        uint64_t FenceValue = 0;
        uint32_t Width = 0;
        uint32_t Height = 0;
        UINT RtvStride = 0;

        void WaitIdle()
        {
            const auto value = ++FenceValue;
            Check(Device->GraphicsQueue->Signal(Fence.Get(), value), "Signal frame fence");
            if (Fence->GetCompletedValue() < value)
            {
                Check(Fence->SetEventOnCompletion(value, Event), "SetEventOnCompletion");
                if (WaitForSingleObject(Event, 10000) != WAIT_OBJECT_0)
                {
                    throw std::runtime_error("Timed out waiting for Direct3D 12 presentation work.");
                }
            }

            Check(Device->Device->GetDeviceRemovedReason(), "Direct3D 12 device status");
        }

        ~State() noexcept
        {
            if (Fence && Event != nullptr)
            {
                try
                {
                    WaitIdle();
                }
                catch (...)
                {
                    // Device-loss diagnostics are reported by the throwing presentation operation.
                }
            }

            if (Event != nullptr)
            {
                CloseHandle(Event);
            }
        }

        void Resize(uint32_t width, uint32_t height)
        {
            WaitIdle();
            for (auto& buffer : Buffers)
            {
                buffer.Reset();
            }

            if (!Swapchain)
            {
                DXGI_SWAP_CHAIN_DESC1 desc
                {
                };
                desc.Width = width;
                desc.Height = height;
                desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                desc.SampleDesc.Count = 1;
                desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
                desc.BufferCount = static_cast<UINT>(Buffers.size());
                desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
                ComPtr<IDXGISwapChain1> swapchain;
                const auto window = reinterpret_cast<HWND>(Device->Surface.WindowHandle);
                Check(Device->Factory->CreateSwapChainForHwnd(Device->GraphicsQueue.Get(), window,
                    &desc, nullptr, nullptr, &swapchain), "CreateSwapChainForHwnd");
                Check(swapchain.As(&Swapchain), "Query IDXGISwapChain3");
                Check(Device->Factory->MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER), "MakeWindowAssociation");
            }
            else
            {
                Check(Swapchain->ResizeBuffers(static_cast<UINT>(Buffers.size()), width, height,
                    DXGI_FORMAT_R8G8B8A8_UNORM, 0), "ResizeBuffers");
            }

            auto handle = RtvHeap->GetCPUDescriptorHandleForHeapStart();
            for (UINT index = 0; index < static_cast<UINT>(Buffers.size()); ++index)
            {
                Check(Swapchain->GetBuffer(index, IID_PPV_ARGS(&Buffers[index])), "Get swapchain buffer");
                Device->Device->CreateRenderTargetView(Buffers[index].Get(), nullptr, handle);
                handle.ptr += RtvStride;
            }

            Width = width;
            Height = height;
        }
    };

    RhiSwapchain::RhiSwapchain() noexcept = default;
    RhiSwapchain::~RhiSwapchain() noexcept = default;

    void RhiSwapchain::Initialize(RhiDevice& device)
    {
        if (m_state || !device.IsInitialized() || device.m_state->Surface.System != WindowSystem::Win32)
        {
            throw std::logic_error("A fresh swapchain and a window-backed device are required.");
        }

        auto state = std::make_unique<State>();
        state->Device = device.m_state.get();
        auto* native = state->Device->Device.Get();
        Check(native->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&state->Allocator)), "CreateCommandAllocator");
        Check(native->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, state->Allocator.Get(),
            nullptr, IID_PPV_ARGS(&state->Commands)), "CreateCommandList");
        Check(state->Commands->Close(), "Close initial command list");
        Check(native->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state->Fence)), "CreateFence");
        state->Event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (state->Event == nullptr)
        {
            throw std::runtime_error("Cannot create Direct3D 12 fence event.");
        }

        D3D12_DESCRIPTOR_HEAP_DESC heap
        {
        };
        heap.NumDescriptors = static_cast<UINT>(state->Buffers.size());
        heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        Check(native->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&state->RtvHeap)), "Create RTV heap");
        state->RtvStride = native->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        m_state = std::move(state);
    }

    void RhiSwapchain::ClearAndPresent(uint32_t width, uint32_t height, const std::array<float, 4>& color)
    {
        if (!m_state)
        {
            throw std::logic_error("Swapchain is not initialized.");
        }

        if (width == 0 || height == 0)
        {
            return;
        }

        auto& state = *m_state;
        if (width != state.Width || height != state.Height)
        {
            state.Resize(width, height);
        }

        Check(state.Allocator->Reset(), "Reset command allocator");
        Check(state.Commands->Reset(state.Allocator.Get(), nullptr), "Reset command list");
        const auto index = state.Swapchain->GetCurrentBackBufferIndex();
        D3D12_RESOURCE_BARRIER barrier
        {
        };
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = state.Buffers[index].Get();
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        state.Commands->ResourceBarrier(1, &barrier);
        auto target = state.RtvHeap->GetCPUDescriptorHandleForHeapStart();
        target.ptr += static_cast<SIZE_T>(index) * state.RtvStride;
        state.Commands->ClearRenderTargetView(target, color.data(), 0, nullptr);
        std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
        state.Commands->ResourceBarrier(1, &barrier);
        Check(state.Commands->Close(), "Close presentation command list");
        ID3D12CommandList* commands[]
        {
            state.Commands.Get(),
        };
        state.Device->GraphicsQueue->ExecuteCommandLists(1, commands);
        const auto result = state.Swapchain->Present(1, 0);
        // Serialize this bootstrap's single allocator/list before reuse or resize.
        state.WaitIdle();
        Check(result, "Present");
    }

    void RhiSwapchain::Shutdown() noexcept
    {
        m_state.reset();
    }
}
