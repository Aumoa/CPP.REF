#include <RhiSwapchain.h>
#include "RhiDeviceState.h"

#include <array>
#include <cstring>
#include <d3d12sdklayers.h>
#include <vector>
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
        ComPtr<ID3D12RootSignature> RootSignature;
        ComPtr<ID3D12PipelineState> Pipeline;
        ComPtr<ID3D12Resource> VertexBuffer;
        D3D12_VERTEX_BUFFER_VIEW VertexView
        {
        };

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
#if defined(_DEBUG)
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

    void RhiSwapchain::CreateGraphics(const RhiGraphicsDesc& desc)
    {
        if (!m_state)
        {
            throw std::logic_error("Swapchain is not initialized.");
        }

        auto* native = m_state->Device->Device.Get();
        D3D12_ROOT_PARAMETER parameter
        {
        };
        parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameter.Constants.Num32BitValues = 16;
        parameter.Constants.ShaderRegister = 0;
        parameter.ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
        D3D12_ROOT_SIGNATURE_DESC rootDesc
        {
        };
        rootDesc.NumParameters = 1;
        rootDesc.pParameters = &parameter;
        rootDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
        ComPtr<ID3DBlob> signature;
        ComPtr<ID3DBlob> errors;
        Check(D3D12SerializeRootSignature(&rootDesc, D3D_ROOT_SIGNATURE_VERSION_1,
            &signature, &errors), "Serialize graphics root signature");
        ComPtr<ID3D12RootSignature> root;
        Check(native->CreateRootSignature(0, signature->GetBufferPointer(), signature->GetBufferSize(),
            IID_PPV_ARGS(&root)), "Create graphics root signature");
        const D3D12_INPUT_ELEMENT_DESC elements[]
        {
            {
                "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0,
            },
            {
                "COLOR", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0,
            },
        };
        static_assert(sizeof(RhiVertex) == 24 && offsetof(RhiVertex, Color) == 12);
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pipelineDesc
        {
        };
        pipelineDesc.pRootSignature = root.Get();
        pipelineDesc.VS.pShaderBytecode = desc.VertexShader.data();
        pipelineDesc.VS.BytecodeLength = desc.VertexShader.size_bytes();
        pipelineDesc.PS.pShaderBytecode = desc.PixelShader.data();
        pipelineDesc.PS.BytecodeLength = desc.PixelShader.size_bytes();
        pipelineDesc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        auto& blend = pipelineDesc.BlendState.RenderTarget[0];
        blend.SrcBlend = D3D12_BLEND_ONE;
        blend.DestBlend = D3D12_BLEND_ZERO;
        blend.BlendOp = D3D12_BLEND_OP_ADD;
        blend.SrcBlendAlpha = D3D12_BLEND_ONE;
        blend.DestBlendAlpha = D3D12_BLEND_ZERO;
        blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        pipelineDesc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
        pipelineDesc.SampleMask = UINT_MAX;
        pipelineDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        pipelineDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        pipelineDesc.RasterizerState.DepthClipEnable = TRUE;
        pipelineDesc.InputLayout.pInputElementDescs = elements;
        pipelineDesc.InputLayout.NumElements = 2;
        pipelineDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pipelineDesc.NumRenderTargets = 1;
        pipelineDesc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
        pipelineDesc.SampleDesc.Count = 1;
        ComPtr<ID3D12PipelineState> pipeline;
        Check(native->CreateGraphicsPipelineState(&pipelineDesc, IID_PPV_ARGS(&pipeline)), "Create graphics pipeline");

        D3D12_HEAP_PROPERTIES heap
        {
        };
        heap.Type = D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC bufferDesc
        {
        };
        bufferDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        bufferDesc.Width = desc.Vertices.size_bytes();
        bufferDesc.Height = 1;
        bufferDesc.DepthOrArraySize = 1;
        bufferDesc.MipLevels = 1;
        bufferDesc.SampleDesc.Count = 1;
        bufferDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        ComPtr<ID3D12Resource> buffer;
        Check(native->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &bufferDesc,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&buffer)), "Create vertex buffer");
        void* mapped = nullptr;
        const D3D12_RANGE readRange
        {
            0, 0,
        };
        Check(buffer->Map(0, &readRange, &mapped), "Map vertex buffer");
        std::memcpy(mapped, desc.Vertices.data(), desc.Vertices.size_bytes());
        buffer->Unmap(0, nullptr);

        m_state->VertexView.BufferLocation = buffer->GetGPUVirtualAddress();
        m_state->VertexView.SizeInBytes = static_cast<UINT>(desc.Vertices.size_bytes());
        m_state->VertexView.StrideInBytes = sizeof(RhiVertex);
        m_state->RootSignature = std::move(root);
        m_state->Pipeline = std::move(pipeline);
        m_state->VertexBuffer = std::move(buffer);
    }

    void RhiSwapchain::Present(uint32_t width, uint32_t height,
        const std::array<float, 4>& color, const RhiDrawCommand* draw)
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
        if (draw != nullptr)
        {
            const D3D12_VIEWPORT viewport
            {
                0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f,
            };
            const D3D12_RECT scissor
            {
                0, 0, static_cast<LONG>(width), static_cast<LONG>(height),
            };
            state.Commands->SetPipelineState(state.Pipeline.Get());
            state.Commands->SetGraphicsRootSignature(state.RootSignature.Get());
            state.Commands->SetGraphicsRoot32BitConstants(0, 16, draw->LocalToClip.data(), 0);
            state.Commands->RSSetViewports(1, &viewport);
            state.Commands->RSSetScissorRects(1, &scissor);
            state.Commands->OMSetRenderTargets(1, &target, FALSE, nullptr);
            state.Commands->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            state.Commands->IASetVertexBuffers(0, 1, &state.VertexView);
            state.Commands->DrawInstanced(draw->VertexCount, 1, draw->FirstVertex, 0);
        }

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
        m_vertexCount = 0;
    }
}
