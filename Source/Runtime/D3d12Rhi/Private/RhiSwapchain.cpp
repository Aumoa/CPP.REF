#include "BuildConfig.h"
#include "RhiSwapchain.h"
#include "RhiDeviceState.h"
#include "RhiPipelineState.h"
#include "RhiTextureState.h"

#include <array>
#include <cstring>
#include <limits>
#include <d3d12sdklayers.h>
#include <vector>
#include <format>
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
                throw std::runtime_error(std::format("{} failed (HRESULT 0x{:x}).",
                    operation, static_cast<unsigned long>(result)));
            }
        }
    }

    struct RhiSwapchain::State
    {
        std::shared_ptr<RhiDevice::State> Device;
        ComPtr<IDXGISwapChain3> Swapchain;
        ComPtr<ID3D12DescriptorHeap> RtvHeap;
        ComPtr<ID3D12DescriptorHeap> DsvHeap;
        ComPtr<ID3D12Resource> Depth;
        std::array<ComPtr<ID3D12Resource>, 2> Buffers;
        ComPtr<ID3D12CommandAllocator> Allocator;
        ComPtr<ID3D12GraphicsCommandList> Commands;
        ComPtr<ID3D12Fence> Fence;
        HANDLE Event = nullptr;
        uint64_t FenceValue = 0;
        uint32_t Width = 0;
        uint32_t Height = 0;
        UINT RtvStride = 0;
        bool AllowsTearing = false;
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
#if LIBE_BUILD_DEBUG
            ComPtr<ID3D12InfoQueue> diagnostics;
            if (SUCCEEDED(Device->Device.As(&diagnostics)))
            {
                std::string errors;
                const auto count = diagnostics->GetNumStoredMessagesAllowedByRetrievalFilter();
                for (uint64_t index = 0; index < count; ++index)
                {
                    SIZE_T size = 0;
                    Check(diagnostics->GetMessage(index, nullptr, &size), "Get debug message size");
                    std::vector<std::byte> storage(size);
                    auto* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
                    Check(diagnostics->GetMessage(index, message, &size), "Get debug message");
                    if (message->Severity == D3D12_MESSAGE_SEVERITY_ERROR ||
                        message->Severity == D3D12_MESSAGE_SEVERITY_CORRUPTION)
                    {
                        errors += message->pDescription;
                        errors += '\n';
                    }
                }

                diagnostics->ClearStoredMessages();
                if (!errors.empty())
                {
                    throw std::runtime_error("Direct3D 12 Validation Error: " + errors);
                }
            }
#endif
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
                const DXGI_SWAP_CHAIN_DESC1 desc
                {
                    .Width = width,
                    .Height = height,
                    .Format = DXGI_FORMAT_R8G8B8A8_UNORM,
                    .SampleDesc =
                    {
                        .Count = 1,
                    },
                    .BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT,
                    .BufferCount = static_cast<UINT>(Buffers.size()),
                    .SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD,
                    .Flags = AllowsTearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0u,
                };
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
                    DXGI_FORMAT_R8G8B8A8_UNORM, AllowsTearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0u), "ResizeBuffers");
            }

            auto handle = RtvHeap->GetCPUDescriptorHandleForHeapStart();
            for (UINT index = 0; index < static_cast<UINT>(Buffers.size()); ++index)
            {
                Check(Swapchain->GetBuffer(index, IID_PPV_ARGS(&Buffers[index])), "Get swapchain buffer");
                const D3D12_RENDER_TARGET_VIEW_DESC view
                {
                    .Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,
                    .ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D,
                    .Texture2D =
                    {
                        .MipSlice = 0,
                        .PlaneSlice = 0,
                    },
                };
                Device->Device->CreateRenderTargetView(Buffers[index].Get(), &view, handle);
                handle.ptr += RtvStride;
            }

            const D3D12_HEAP_PROPERTIES heap
            {
                .Type = D3D12_HEAP_TYPE_DEFAULT,
            };
            const D3D12_RESOURCE_DESC depthDesc
            {
                .Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D,
                .Width = width,
                .Height = height,
                .DepthOrArraySize = 1,
                .MipLevels = 1,
                .Format = DXGI_FORMAT_D32_FLOAT,
                .SampleDesc =
                {
                    .Count = 1,
                },
                .Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL | D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE,
            };
            const D3D12_CLEAR_VALUE depthClear
            {
                .Format = DXGI_FORMAT_D32_FLOAT,
                .DepthStencil =
                {
                    .Depth = 1.0f,
                },
            };
            Check(Device->Device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &depthDesc,
                D3D12_RESOURCE_STATE_DEPTH_WRITE, &depthClear, IID_PPV_ARGS(Depth.ReleaseAndGetAddressOf())),
                "Create swapchain depth buffer");
            Device->Device->CreateDepthStencilView(Depth.Get(), nullptr,
                DsvHeap->GetCPUDescriptorHandleForHeapStart());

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
        state->Device = device.m_state;
        BOOL allowTearing = FALSE;
        const auto support = state->Device->Factory->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING,
            &allowTearing, sizeof(allowTearing));
        state->AllowsTearing = SUCCEEDED(support) && allowTearing;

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

        const D3D12_DESCRIPTOR_HEAP_DESC heap
        {
            .Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV,
            .NumDescriptors = static_cast<UINT>(state->Buffers.size()),
        };
        Check(native->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&state->RtvHeap)), "Create RTV heap");
        const D3D12_DESCRIPTOR_HEAP_DESC depthHeap
        {
            .Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV,
            .NumDescriptors = 1,
        };
        Check(native->CreateDescriptorHeap(&depthHeap, IID_PPV_ARGS(&state->DsvHeap)), "Create DSV heap");
        state->RtvStride = native->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        m_deviceIdentity = device.m_state.get();
        m_state = std::move(state);
    }

    void RhiSwapchain::PresentNative(uint32_t width, uint32_t height,
        const std::array<float, 4>& color, std::span<const RhiDrawCommand> commands)
    {
        check(m_state);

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
            .Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION,
            .Transition =
            {
                .pResource = state.Buffers[index].Get(),
                .Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                .StateBefore = D3D12_RESOURCE_STATE_PRESENT,
                .StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET,
            },
        };
        state.Commands->ResourceBarrier(1, &barrier);
        auto target = state.RtvHeap->GetCPUDescriptorHandleForHeapStart();
        target.ptr += static_cast<SIZE_T>(index) * state.RtvStride;
        state.Commands->ClearRenderTargetView(target, color.data(), 0, nullptr);
        const auto depth = state.DsvHeap->GetCPUDescriptorHandleForHeapStart();
        state.Commands->ClearDepthStencilView(depth, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
        for (const auto& draw : commands)
        {
            const auto& pipeline = *draw.Pipeline->m_state;
            const D3D12_VIEWPORT viewport
            {
                static_cast<float>(draw.Viewport.X), static_cast<float>(draw.Viewport.Y),
                static_cast<float>(draw.Viewport.Width), static_cast<float>(draw.Viewport.Height), 0.0f, 1.0f,
            };
            const D3D12_RECT scissor
            {
                static_cast<LONG>(draw.Viewport.X), static_cast<LONG>(draw.Viewport.Y),
                static_cast<LONG>(draw.Viewport.X + draw.Viewport.Width),
                static_cast<LONG>(draw.Viewport.Y + draw.Viewport.Height),
            };
            state.Commands->SetPipelineState(pipeline.Pipeline.Get());
            state.Commands->SetGraphicsRootSignature(pipeline.RootSignature.Get());
            if (draw.ConstantCount != 0)
            {
                state.Commands->SetGraphicsRoot32BitConstants(0, draw.ConstantCount, draw.Constants.data(), 0);
            }
            state.Commands->RSSetViewports(1, &viewport);
            state.Commands->RSSetScissorRects(1, &scissor);
            state.Commands->OMSetRenderTargets(1, &target, FALSE, pipeline.DepthTest ? &depth : nullptr);
            state.Commands->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            if (pipeline.VertexBuffer)
            {
                state.Commands->IASetVertexBuffers(0, 1, &pipeline.VertexView);
            }
            if (draw.Texture)
            {
                auto& texture = *draw.Texture->m_state;
                ID3D12DescriptorHeap* heaps[]
                {
                    texture.Heap.Get(),
                };
                state.Commands->SetDescriptorHeaps(1, heaps);
                state.Commands->SetGraphicsRootDescriptorTable(1, texture.Heap->GetGPUDescriptorHandleForHeapStart());
            }
            state.Commands->DrawInstanced(draw.VertexCount, 1, draw.FirstVertex, 0);
        }

        std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
        state.Commands->ResourceBarrier(1, &barrier);
        Check(state.Commands->Close(), "Close presentation command list");
        ID3D12CommandList* commandLists[]
        {
            state.Commands.Get(),
        };
        state.Device->GraphicsQueue->ExecuteCommandLists(1, commandLists);
        // Windowed VSync-off requires matching creation, resize and present flags when supported.
        const UINT presentFlags = state.AllowsTearing ? DXGI_PRESENT_ALLOW_TEARING : 0u;
        const auto result = state.Swapchain->Present(0, presentFlags);
        // Serialize this bootstrap's single allocator/list before reuse or resize.
        state.WaitIdle();
        Check(result, "Present");
    }

    void RhiSwapchain::Shutdown() noexcept
    {
        m_commands.clear();
        m_state.reset();
        m_deviceIdentity = nullptr;
        m_recording = false;
    }
}
