#include "RhiSwapchain.h"
#include "RhiDeviceState.h"

#include <array>
#include <cstring>
#include <limits>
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
        struct PipelineData
        {
            ComPtr<ID3D12RootSignature> RootSignature;
            ComPtr<ID3D12PipelineState> Pipeline;
            ComPtr<ID3D12Resource> VertexBuffer;
            D3D12_VERTEX_BUFFER_VIEW VertexView
            {
            };
        };
        std::vector<PipelineData> Pipelines;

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
        if (m_retired || m_state || !device.IsInitialized() || device.m_state->Surface.System != WindowSystem::Win32)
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

        const D3D12_DESCRIPTOR_HEAP_DESC heap
        {
            .Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV,
            .NumDescriptors = static_cast<UINT>(state->Buffers.size()),
        };
        Check(native->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&state->RtvHeap)), "Create RTV heap");
        state->RtvStride = native->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        m_state = std::move(state);
    }

    void RhiSwapchain::CreateNativePipeline(const RhiPipelineDesc& desc)
    {
        if (!m_state)
        {
            throw std::logic_error("Swapchain is not initialized.");
        }

        auto* native = m_state->Device->Device.Get();
        const D3D12_ROOT_PARAMETER parameter
        {
            .ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS,
            .Constants =
            {
                .ShaderRegister = 0,
                .Num32BitValues = 16,
            },
            .ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX,
        };
        const D3D12_ROOT_SIGNATURE_DESC rootDesc
        {
            .NumParameters = 1,
            .pParameters = &parameter,
            .Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT,
        };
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
        const D3D12_RENDER_TARGET_BLEND_DESC blend
        {
            .BlendEnable = desc.AlphaBlend ? TRUE : FALSE,
            .SrcBlend = desc.AlphaBlend ? D3D12_BLEND_SRC_ALPHA : D3D12_BLEND_ONE,
            .DestBlend = desc.AlphaBlend ? D3D12_BLEND_INV_SRC_ALPHA : D3D12_BLEND_ZERO,
            .BlendOp = D3D12_BLEND_OP_ADD,
            .SrcBlendAlpha = D3D12_BLEND_ONE,
            .DestBlendAlpha = desc.AlphaBlend ? D3D12_BLEND_INV_SRC_ALPHA : D3D12_BLEND_ZERO,
            .BlendOpAlpha = D3D12_BLEND_OP_ADD,
            .RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL,
        };
        const D3D12_GRAPHICS_PIPELINE_STATE_DESC pipelineDesc
        {
            .pRootSignature = root.Get(),
            .VS =
            {
                .pShaderBytecode = desc.VertexShader.data(),
                .BytecodeLength = desc.VertexShader.size_bytes(),
            },
            .PS =
            {
                .pShaderBytecode = desc.PixelShader.data(),
                .BytecodeLength = desc.PixelShader.size_bytes(),
            },
            .BlendState =
            {
                .RenderTarget =
                {
                    blend,
                },
            },
            .SampleMask = UINT_MAX,
            .RasterizerState =
            {
                .FillMode = D3D12_FILL_MODE_SOLID,
                .CullMode = D3D12_CULL_MODE_NONE,
                .DepthClipEnable = TRUE,
            },
            .DepthStencilState =
            {
                .DepthFunc = D3D12_COMPARISON_FUNC_LESS,
            },
            .InputLayout =
            {
                .pInputElementDescs = desc.Vertices.empty() ? nullptr : elements,
                .NumElements = desc.Vertices.empty() ? 0u : 2u,
            },
            .PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
            .NumRenderTargets = 1,
            .RTVFormats =
            {
                DXGI_FORMAT_R8G8B8A8_UNORM,
            },
            .SampleDesc =
            {
                .Count = 1,
            },
        };
        ComPtr<ID3D12PipelineState> pipeline;
        Check(native->CreateGraphicsPipelineState(&pipelineDesc, IID_PPV_ARGS(&pipeline)), "Create graphics pipeline");

        State::PipelineData result;
        result.RootSignature = std::move(root);
        result.Pipeline = std::move(pipeline);
        if (!desc.Vertices.empty())
        {
            ComPtr<ID3D12Resource> buffer;
            const D3D12_HEAP_PROPERTIES heap
            {
                .Type = D3D12_HEAP_TYPE_UPLOAD,
            };
            const D3D12_RESOURCE_DESC bufferDesc
            {
                .Dimension = D3D12_RESOURCE_DIMENSION_BUFFER,
                .Width = desc.Vertices.size_bytes(),
                .Height = 1,
                .DepthOrArraySize = 1,
                .MipLevels = 1,
                .SampleDesc =
                {
                    .Count = 1,
                },
                .Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR,
            };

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
            result.VertexView = D3D12_VERTEX_BUFFER_VIEW
            {
                .BufferLocation = buffer->GetGPUVirtualAddress(),
                .SizeInBytes = static_cast<UINT>(desc.Vertices.size_bytes()),
                .StrideInBytes = sizeof(RhiVertex),
            };
            result.VertexBuffer = std::move(buffer);
        }
        m_state->Pipelines.push_back(std::move(result));
    }

    void RhiSwapchain::PresentNative(uint32_t width, uint32_t height,
        const std::array<float, 4>& color, std::span<const RhiDrawCommand> commands)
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
        for (const auto& draw : commands)
        {
            const auto& pipeline = state.Pipelines[draw.Pipeline.Index];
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
            state.Commands->OMSetRenderTargets(1, &target, FALSE, nullptr);
            state.Commands->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            if (pipeline.VertexBuffer)
            {
                state.Commands->IASetVertexBuffers(0, 1, &pipeline.VertexView);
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
        const auto result = state.Swapchain->Present(1, 0);
        // Serialize this bootstrap's single allocator/list before reuse or resize.
        state.WaitIdle();
        Check(result, "Present");
    }

    void RhiSwapchain::DestroyNativePipeline(uint32_t index)
    {
        m_state->WaitIdle();
        m_state->Pipelines[index] = State::PipelineData();
    }

    void RhiSwapchain::Shutdown() noexcept
    {
        if (m_state)
        {
            if (m_generation == std::numeric_limits<uint64_t>::max())
            {
                m_retired = true;
            }
            else
            {
                ++m_generation;
            }
        }
        m_state.reset();
        m_vertexCounts.clear();
        m_commands.clear();
        m_recording = false;
    }
}
