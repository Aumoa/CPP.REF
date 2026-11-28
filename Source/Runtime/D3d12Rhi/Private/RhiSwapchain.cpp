#include "BuildConfig.h"
#include "RhiSwapchain.h"
#include "RhiOffscreenTarget.h"
#include "RhiDeviceState.h"
#include "RhiPipelineState.h"
#include "RhiTextureState.h"

#include <array>
#include <cstring>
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

    class D3d12FrameTarget
    {
    public:
        std::shared_ptr<RhiDevice::State> Device;
        ComPtr<IDXGISwapChain3> Swapchain;
        ComPtr<ID3D12DescriptorHeap> RtvHeap;
        ComPtr<ID3D12DescriptorHeap> DsvHeap;
        ComPtr<ID3D12Resource> Depth;
        ComPtr<ID3D12Resource> DepthMap;
        ComPtr<ID3D12DescriptorHeap> DepthMapDsv;
        ComPtr<ID3D12DescriptorHeap> DepthMapSrv;
        ComPtr<ID3D12Resource> OffscreenColor;
        ComPtr<ID3D12Resource> Readback;
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT ReadbackLayout;
        UINT64 ReadbackSize = 0;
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

        bool IsOffscreen() const noexcept
        {
            return Device->Surface.System == WindowSystem::Unknown;
        }

        void Initialize();
        void Submit(uint32_t width, uint32_t height, const std::array<float, 4>& color,
            std::span<const RhiDrawCommand> commands, const RhiDepthMapPass& depthMap);
        void CreateDepthMap();
        void EncodeDraw(const RhiDrawCommand& draw, const RhiDepthMapPass& depthMap);
        std::vector<uint8_t> ReadPixels();

        void WaitIdle()
        {
            const auto value = ++FenceValue;
            Check(Device->GraphicsQueue->Signal(Fence.Get(), value), "Signal frame fence");
            if (Fence->GetCompletedValue() < value)
            {
                Check(Fence->SetEventOnCompletion(value, Event), "SetEventOnCompletion");
                if (WaitForSingleObject(Event, 10000) != WAIT_OBJECT_0)
                {
                    throw std::runtime_error("Timed out waiting for Direct3D 12 frame work.");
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

        ~D3d12FrameTarget() noexcept
        {
            if (Fence && Event != nullptr)
            {
                try
                {
                    WaitIdle();
                }
                catch (...)
                {
                    // Device-loss diagnostics are reported by the throwing submission operation.
                }
            }

            if (Event != nullptr)
            {
                CloseHandle(Event);
            }
        }

        void ResizeWindow(uint32_t width, uint32_t height)
        {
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
                CreateColorView(Buffers[index].Get(), handle);
                handle.ptr += RtvStride;
            }
        }

        void CreateColorView(ID3D12Resource* color, D3D12_CPU_DESCRIPTOR_HANDLE handle)
        {
            const D3D12_RENDER_TARGET_VIEW_DESC view
            {
                .Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,
                .ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D,
            };
            Device->Device->CreateRenderTargetView(color, &view, handle);
        }

        void ResizeOffscreen(uint32_t width, uint32_t height)
        {
            const D3D12_HEAP_PROPERTIES gpuHeap
            {
                .Type = D3D12_HEAP_TYPE_DEFAULT,
            };
            const D3D12_RESOURCE_DESC colorDesc
            {
                .Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D,
                .Width = width,
                .Height = height,
                .DepthOrArraySize = 1,
                .MipLevels = 1,
                .Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,
                .SampleDesc =
                {
                    .Count = 1,
                },
                .Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
            };
            Check(Device->Device->CreateCommittedResource(&gpuHeap, D3D12_HEAP_FLAG_NONE, &colorDesc,
                D3D12_RESOURCE_STATE_COPY_SOURCE, nullptr, IID_PPV_ARGS(OffscreenColor.ReleaseAndGetAddressOf())),
                "Create offscreen color texture");
            CreateColorView(OffscreenColor.Get(), RtvHeap->GetCPUDescriptorHandleForHeapStart());

            Device->Device->GetCopyableFootprints(&colorDesc, 0, 1, 0, &ReadbackLayout, nullptr, nullptr, &ReadbackSize);

            const D3D12_HEAP_PROPERTIES cpuHeap
            {
                .Type = D3D12_HEAP_TYPE_READBACK,
            };
            const D3D12_RESOURCE_DESC readbackDesc
            {
                .Dimension = D3D12_RESOURCE_DIMENSION_BUFFER,
                .Width = ReadbackSize,
                .Height = 1,
                .DepthOrArraySize = 1,
                .MipLevels = 1,
                .SampleDesc =
                {
                    .Count = 1,
                },
                .Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR,
            };
            Check(Device->Device->CreateCommittedResource(&cpuHeap, D3D12_HEAP_FLAG_NONE, &readbackDesc,
                D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(Readback.ReleaseAndGetAddressOf())),
                "Create offscreen readback buffer");
        }

        void Resize(uint32_t width, uint32_t height)
        {
            WaitIdle();
            Width = 0;
            Height = 0;
            if (IsOffscreen())
            {
                ResizeOffscreen(width, height);
            }
            else
            {
                ResizeWindow(width, height);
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
                "Create frame depth buffer");
            Device->Device->CreateDepthStencilView(Depth.Get(), nullptr,
                DsvHeap->GetCPUDescriptorHandleForHeapStart());

            Width = width;
            Height = height;
        }
    };

    void D3d12FrameTarget::Initialize()
    {
        if (!IsOffscreen())
        {
            BOOL allowTearing = FALSE;
            const auto support = Device->Factory->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING,
                &allowTearing, sizeof(allowTearing));
            AllowsTearing = SUCCEEDED(support) && allowTearing;
        }

        auto* native = Device->Device.Get();
        Check(native->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&Allocator)), "CreateCommandAllocator");
        Check(native->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, Allocator.Get(),
            nullptr, IID_PPV_ARGS(&Commands)), "CreateCommandList");
        Check(Commands->Close(), "Close initial command list");
        Check(native->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&Fence)), "CreateFence");
        Event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (Event == nullptr)
        {
            throw std::runtime_error("Cannot create Direct3D 12 fence event.");
        }

        const D3D12_DESCRIPTOR_HEAP_DESC heap
        {
            .Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV,
            .NumDescriptors = IsOffscreen() ? 1u : static_cast<UINT>(Buffers.size()),
        };
        Check(native->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&RtvHeap)), "Create RTV heap");
        const D3D12_DESCRIPTOR_HEAP_DESC depthHeap
        {
            .Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV,
            .NumDescriptors = 1,
        };
        Check(native->CreateDescriptorHeap(&depthHeap, IID_PPV_ARGS(&DsvHeap)), "Create DSV heap");
        RtvStride = native->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    }

    void D3d12FrameTarget::CreateDepthMap()
    {
        auto* native = Device->Device.Get();
        const D3D12_HEAP_PROPERTIES heap
        {
            .Type = D3D12_HEAP_TYPE_DEFAULT,
        };
        const D3D12_RESOURCE_DESC resource
        {
            .Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D,
            .Width = RhiDepthMapPass::kResolution,
            .Height = RhiDepthMapPass::kResolution,
            .DepthOrArraySize = 1,
            .MipLevels = 1,
            .Format = DXGI_FORMAT_R32_TYPELESS,
            .SampleDesc =
            {
                .Count = 1,
            },
            .Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL,
        };
        const D3D12_CLEAR_VALUE clear
        {
            .Format = DXGI_FORMAT_D32_FLOAT,
            .DepthStencil =
            {
                .Depth = 1.0f,
            },
        };
        const D3D12_DESCRIPTOR_HEAP_DESC dsvHeap
        {
            .Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV,
            .NumDescriptors = 1,
        };
        const D3D12_DESCRIPTOR_HEAP_DESC srvHeap
        {
            .Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,
            .NumDescriptors = 1,
            .Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,
        };
        Check(native->CreateDescriptorHeap(&dsvHeap, IID_PPV_ARGS(DepthMapDsv.ReleaseAndGetAddressOf())),
            "Create depth map DSV heap");
        Check(native->CreateDescriptorHeap(&srvHeap, IID_PPV_ARGS(DepthMapSrv.ReleaseAndGetAddressOf())),
            "Create depth map SRV heap");
        Check(native->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &resource,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &clear, IID_PPV_ARGS(&DepthMap)), "Create depth map");

        const D3D12_DEPTH_STENCIL_VIEW_DESC dsv
        {
            .Format = DXGI_FORMAT_D32_FLOAT,
            .ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D,
            .Texture2D =
            {
                .MipSlice = 0,
            },
        };
        const D3D12_SHADER_RESOURCE_VIEW_DESC srv
        {
            .Format = DXGI_FORMAT_R32_FLOAT,
            .ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D,
            .Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING,
            .Texture2D =
            {
                .MipLevels = 1,
            },
        };
        native->CreateDepthStencilView(DepthMap.Get(), &dsv, DepthMapDsv->GetCPUDescriptorHandleForHeapStart());
        native->CreateShaderResourceView(DepthMap.Get(), &srv, DepthMapSrv->GetCPUDescriptorHandleForHeapStart());
    }

    void D3d12FrameTarget::EncodeDraw(const RhiDrawCommand& draw, const RhiDepthMapPass& depthMap)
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
        Commands->SetPipelineState(pipeline.Pipeline.Get());
        Commands->SetGraphicsRootSignature(pipeline.RootSignature.Get());
        if (draw.ConstantCount != 0)
        {
            Commands->SetGraphicsRoot32BitConstants(0, draw.ConstantCount, draw.Constants.data(), 0);
        }
        Commands->RSSetViewports(1, &viewport);
        Commands->RSSetScissorRects(1, &scissor);
        Commands->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        if (pipeline.VertexBuffer)
        {
            Commands->IASetVertexBuffers(0, 1, &pipeline.VertexView);
        }
        if (draw.Texture)
        {
            auto& texture = *draw.Texture->m_state;
            ID3D12DescriptorHeap* heaps[]
            {
                texture.Heap.Get(),
            };
            Commands->SetDescriptorHeaps(1, heaps);
            Commands->SetGraphicsRootDescriptorTable(1, texture.Heap->GetGPUDescriptorHandleForHeapStart());
        }
        if (draw.Pipeline->m_samplesDepthMap)
        {
            ID3D12DescriptorHeap* heaps[]
            {
                DepthMapSrv.Get(),
            };
            Commands->SetDescriptorHeaps(1, heaps);
            Commands->SetGraphicsRootDescriptorTable(1, DepthMapSrv->GetGPUDescriptorHandleForHeapStart());
            const auto& transform = depthMap.SampleTransforms[draw.DepthMapTransformIndex];
            Commands->SetGraphicsRoot32BitConstants(2, static_cast<UINT>(transform.size()), transform.data(), 0);
        }
        Commands->DrawInstanced(draw.VertexCount, 1, draw.FirstVertex, 0);
    }

    void D3d12FrameTarget::Submit(uint32_t width, uint32_t height,
        const std::array<float, 4>& color, std::span<const RhiDrawCommand> commands, const RhiDepthMapPass& depthMap)
    {
        if (width != Width || height != Height)
        {
            Resize(width, height);
        }

        if (depthMap.IsEnabled() && !DepthMap)
        {
            CreateDepthMap();
        }

        const bool offscreen = IsOffscreen();
        Check(Allocator->Reset(), "Reset command allocator");
        Check(Commands->Reset(Allocator.Get(), nullptr), "Reset command list");
        if (depthMap.IsEnabled())
        {
            D3D12_RESOURCE_BARRIER depthBarrier
            {
                .Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION,
                .Transition =
                {
                    .pResource = DepthMap.Get(),
                    .Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    .StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                    .StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE,
                },
            };
            Commands->ResourceBarrier(1, &depthBarrier);
            const auto depthTarget = DepthMapDsv->GetCPUDescriptorHandleForHeapStart();
            Commands->ClearDepthStencilView(depthTarget, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
            Commands->OMSetRenderTargets(0, nullptr, FALSE, &depthTarget);
            for (const auto& draw : depthMap.Commands)
            {
                EncodeDraw(draw, depthMap);
            }

            std::swap(depthBarrier.Transition.StateBefore, depthBarrier.Transition.StateAfter);
            Commands->ResourceBarrier(1, &depthBarrier);
        }

        const auto index = offscreen ? 0u : Swapchain->GetCurrentBackBufferIndex();
        D3D12_RESOURCE_BARRIER barrier
        {
            .Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION,
            .Transition =
            {
                .pResource = offscreen ? OffscreenColor.Get() : Buffers[index].Get(),
                .Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                .StateBefore = offscreen ? D3D12_RESOURCE_STATE_COPY_SOURCE : D3D12_RESOURCE_STATE_PRESENT,
                .StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET,
            },
        };
        Commands->ResourceBarrier(1, &barrier);
        auto target = RtvHeap->GetCPUDescriptorHandleForHeapStart();
        target.ptr += static_cast<SIZE_T>(index) * RtvStride;
        Commands->ClearRenderTargetView(target, color.data(), 0, nullptr);
        const auto depth = DsvHeap->GetCPUDescriptorHandleForHeapStart();
        Commands->ClearDepthStencilView(depth, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
        for (const auto& draw : commands)
        {
            Commands->OMSetRenderTargets(1, &target, FALSE, draw.Pipeline->m_state->DepthTest ? &depth : nullptr);
            EncodeDraw(draw, depthMap);
        }

        std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
        Commands->ResourceBarrier(1, &barrier);
        if (offscreen)
        {
            const D3D12_TEXTURE_COPY_LOCATION source
            {
                .pResource = OffscreenColor.Get(),
                .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX,
                .SubresourceIndex = 0,
            };
            const D3D12_TEXTURE_COPY_LOCATION destination
            {
                .pResource = Readback.Get(),
                .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT,
                .PlacedFootprint = ReadbackLayout,
            };
            Commands->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
        }

        Check(Commands->Close(), "Close frame command list");
        ID3D12CommandList* commandLists[]
        {
            Commands.Get(),
        };
        Device->GraphicsQueue->ExecuteCommandLists(1, commandLists);
        HRESULT result = S_OK;
        if (!offscreen)
        {
            // Windowed VSync-off requires matching creation, resize and present flags when supported.
            const UINT presentFlags = AllowsTearing ? DXGI_PRESENT_ALLOW_TEARING : 0u;
            result = Swapchain->Present(0, presentFlags);
        }

        // Serialize this bootstrap's single allocator/list before reuse or resize.
        WaitIdle();
        Check(result, "Present");
    }

    std::vector<uint8_t> D3d12FrameTarget::ReadPixels()
    {
        const auto rowSize = static_cast<size_t>(Width) * 4;
        std::vector<uint8_t> pixels(rowSize * Height);
        const D3D12_RANGE readRange
        {
            .Begin = static_cast<SIZE_T>(ReadbackLayout.Offset),
            .End = static_cast<SIZE_T>(ReadbackLayout.Offset + (Height - 1ull) * ReadbackLayout.Footprint.RowPitch + rowSize),
        };
        void* mapped = nullptr;
        Check(Readback->Map(0, &readRange, &mapped), "Map offscreen readback");
        const auto* source = static_cast<const uint8_t*>(mapped) + ReadbackLayout.Offset;
        for (uint32_t y = 0; y < Height; ++y)
        {
            std::memcpy(pixels.data() + y * rowSize, source + static_cast<size_t>(y) * ReadbackLayout.Footprint.RowPitch,
                rowSize);
        }

        const D3D12_RANGE writtenRange
        {
            .Begin = 0,
            .End = 0,
        };
        Readback->Unmap(0, &writtenRange);
        return pixels;
    }

    struct RhiSwapchain::State final : D3d12FrameTarget
    {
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
        state->Initialize();
        m_deviceIdentity = device.m_state.get();
        m_state = std::move(state);
    }

    void RhiSwapchain::PresentNative(uint32_t width, uint32_t height,
        const std::array<float, 4>& color, std::span<const RhiDrawCommand> commands,
        const RhiDepthMapPass& depthMap)
    {
        m_state->Submit(width, height, color, commands, depthMap);
    }

    struct RhiOffscreenTarget::State final : D3d12FrameTarget
    {
    };

    RhiOffscreenTarget::RhiOffscreenTarget() noexcept = default;
    RhiOffscreenTarget::~RhiOffscreenTarget() noexcept = default;

    void RhiOffscreenTarget::Initialize(RhiDevice& device)
    {
        if (m_state || !device.IsInitialized() || device.m_state->Surface.System != WindowSystem::Unknown)
        {
            throw std::logic_error("A fresh offscreen target and a headless device are required.");
        }

        auto state = std::make_unique<State>();
        state->Device = device.m_state;
        state->Initialize();
        m_deviceIdentity = device.m_state.get();
        m_state = std::move(state);
    }

    std::vector<uint8_t> RhiOffscreenTarget::ReadPixels()
    {
        EndRecording();
        try
        {
            m_state->Submit(m_width, m_height, m_clearColor, m_commands, m_depthMap);
            CancelFrame();
            return m_state->ReadPixels();
        }
        catch (...)
        {
            CancelFrame();
            throw;
        }
    }

    void RhiOffscreenTarget::Shutdown() noexcept
    {
        CancelFrame();
        m_state.reset();
        m_deviceIdentity = nullptr;
    }

    void RhiSwapchain::Shutdown() noexcept
    {
        CancelFrame();
        m_state.reset();
        m_deviceIdentity = nullptr;
        m_recording = false;
    }
}
