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
        RhiDevice::State* m_device = nullptr;
        ComPtr<IDXGISwapChain3> m_swapchain;
        ComPtr<ID3D12DescriptorHeap> m_rtvHeap;
        std::array<ComPtr<ID3D12Resource>, 2> m_buffers;
        ComPtr<ID3D12CommandAllocator> m_allocator;
        ComPtr<ID3D12GraphicsCommandList> m_commands;
        ComPtr<ID3D12Fence> m_fence;
        HANDLE m_event = nullptr;
        uint64_t m_fenceValue = 0;
        uint32_t m_width = 0;
        uint32_t m_height = 0;
        UINT m_rtvStride = 0;

        void WaitIdle()
        {
            const auto value = ++m_fenceValue;
            Check(m_device->m_graphicsQueue->Signal(m_fence.Get(), value), "Signal frame fence");
            if (m_fence->GetCompletedValue() < value)
            {
                Check(m_fence->SetEventOnCompletion(value, m_event), "SetEventOnCompletion");
                if (WaitForSingleObject(m_event, 10000) != WAIT_OBJECT_0)
                {
                    throw std::runtime_error("Timed out waiting for Direct3D 12 presentation work.");
                }
            }

            Check(m_device->m_device->GetDeviceRemovedReason(), "Direct3D 12 device status");
        }

        ~State() noexcept
        {
            if (m_fence && m_event != nullptr)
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

            if (m_event != nullptr)
            {
                CloseHandle(m_event);
            }
        }

        void Resize(uint32_t width, uint32_t height)
        {
            WaitIdle();
            for (auto& buffer : m_buffers)
            {
                buffer.Reset();
            }

            if (!m_swapchain)
            {
                DXGI_SWAP_CHAIN_DESC1 desc
                {
                };
                desc.Width = width;
                desc.Height = height;
                desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                desc.SampleDesc.Count = 1;
                desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
                desc.BufferCount = static_cast<UINT>(m_buffers.size());
                desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
                ComPtr<IDXGISwapChain1> swapchain;
                const auto window = reinterpret_cast<HWND>(m_device->m_surface.m_window);
                Check(m_device->m_factory->CreateSwapChainForHwnd(m_device->m_graphicsQueue.Get(), window,
                    &desc, nullptr, nullptr, &swapchain), "CreateSwapChainForHwnd");
                Check(swapchain.As(&m_swapchain), "Query IDXGISwapChain3");
                Check(m_device->m_factory->MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER), "MakeWindowAssociation");
            }
            else
            {
                Check(m_swapchain->ResizeBuffers(static_cast<UINT>(m_buffers.size()), width, height,
                    DXGI_FORMAT_R8G8B8A8_UNORM, 0), "ResizeBuffers");
            }

            auto handle = m_rtvHeap->GetCPUDescriptorHandleForHeapStart();
            for (UINT index = 0; index < static_cast<UINT>(m_buffers.size()); ++index)
            {
                Check(m_swapchain->GetBuffer(index, IID_PPV_ARGS(&m_buffers[index])), "Get swapchain buffer");
                m_device->m_device->CreateRenderTargetView(m_buffers[index].Get(), nullptr, handle);
                handle.ptr += m_rtvStride;
            }

            m_width = width;
            m_height = height;
        }
    };

    RhiSwapchain::RhiSwapchain() noexcept = default;
    RhiSwapchain::~RhiSwapchain() noexcept = default;

    void RhiSwapchain::Initialize(RhiDevice& device)
    {
        if (m_state || !device.IsInitialized() || device.m_state->m_surface.m_system != WindowSystem::Win32)
        {
            throw std::logic_error("A fresh swapchain and a window-backed device are required.");
        }

        auto state = std::make_unique<State>();
        state->m_device = device.m_state.get();
        auto* native = state->m_device->m_device.Get();
        Check(native->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&state->m_allocator)), "CreateCommandAllocator");
        Check(native->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, state->m_allocator.Get(),
            nullptr, IID_PPV_ARGS(&state->m_commands)), "CreateCommandList");
        Check(state->m_commands->Close(), "Close initial command list");
        Check(native->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state->m_fence)), "CreateFence");
        state->m_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (state->m_event == nullptr)
        {
            throw std::runtime_error("Cannot create Direct3D 12 fence event.");
        }

        D3D12_DESCRIPTOR_HEAP_DESC heap
        {
        };
        heap.NumDescriptors = static_cast<UINT>(state->m_buffers.size());
        heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        Check(native->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&state->m_rtvHeap)), "Create RTV heap");
        state->m_rtvStride = native->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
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
        if (width != state.m_width || height != state.m_height)
        {
            state.Resize(width, height);
        }

        Check(state.m_allocator->Reset(), "Reset command allocator");
        Check(state.m_commands->Reset(state.m_allocator.Get(), nullptr), "Reset command list");
        const auto index = state.m_swapchain->GetCurrentBackBufferIndex();
        D3D12_RESOURCE_BARRIER barrier
        {
        };
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = state.m_buffers[index].Get();
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        state.m_commands->ResourceBarrier(1, &barrier);
        auto target = state.m_rtvHeap->GetCPUDescriptorHandleForHeapStart();
        target.ptr += static_cast<SIZE_T>(index) * state.m_rtvStride;
        state.m_commands->ClearRenderTargetView(target, color.data(), 0, nullptr);
        std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
        state.m_commands->ResourceBarrier(1, &barrier);
        Check(state.m_commands->Close(), "Close presentation command list");
        ID3D12CommandList* commands[]
        {
            state.m_commands.Get(),
        };
        state.m_device->m_graphicsQueue->ExecuteCommandLists(1, commands);
        const auto result = state.m_swapchain->Present(1, 0);
        // Serialize this bootstrap's single allocator/list before reuse or resize.
        state.WaitIdle();
        Check(result, "Present");
    }

    void RhiSwapchain::Shutdown() noexcept
    {
        m_state.reset();
    }
}
