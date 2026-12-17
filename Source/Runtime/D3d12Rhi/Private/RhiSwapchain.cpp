#include "BuildConfig.h"
#include "RhiSwapchain.h"
#include "RhiOffscreenTarget.h"
#include "RhiDeviceState.h"
#include "RhiPipelineState.h"
#include "RhiTextureState.h"
#include "D3d12GpuTimer.h"

#include <algorithm>
#include <array>
#include <cstring>
#pragma push_macro("TEXT")
#undef TEXT
#include <d3d12sdklayers.h>
#pragma pop_macro("TEXT")
#include <vector>
#include <format>
#include <stdexcept>
#include <utility>
#include <unordered_map>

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

    namespace
    {
        D3D12_RESOURCE_BARRIER Transition(ID3D12Resource* resource,
            D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
        {
            return D3D12_RESOURCE_BARRIER
            {
                .Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION,
                .Transition =
                {
                    .pResource = resource,
                    .Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    .StateBefore = before,
                    .StateAfter = after,
                },
            };
        }

        D3D12_RESOURCE_BARRIER UnorderedAccessBarrier(ID3D12Resource* resource)
        {
            return D3D12_RESOURCE_BARRIER
            {
                .Type = D3D12_RESOURCE_BARRIER_TYPE_UAV,
                .UAV =
                {
                    .pResource = resource,
                },
            };
        }

        ComPtr<ID3D12Resource> CreateRayBuffer(ID3D12Device* device, uint64_t size,
            D3D12_HEAP_TYPE memory, D3D12_RESOURCE_STATES initialState)
        {
            const D3D12_HEAP_PROPERTIES heap
            {
                .Type = memory,
            };
            const D3D12_RESOURCE_DESC desc
            {
                .Dimension = D3D12_RESOURCE_DIMENSION_BUFFER,
                .Width = size,
                .Height = 1,
                .DepthOrArraySize = 1,
                .MipLevels = 1,
                .SampleDesc =
                {
                    .Count = 1,
                },
                .Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR,
                .Flags = memory == D3D12_HEAP_TYPE_DEFAULT
                    ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS : D3D12_RESOURCE_FLAG_NONE,
            };
            ComPtr<ID3D12Resource> buffer;
            Check(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, initialState,
                nullptr, IID_PPV_ARGS(&buffer)), "Create ray tracing buffer");
            return buffer;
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
        ComPtr<ID3D12Resource> GBuffer;
        ComPtr<ID3D12DescriptorHeap> GBufferRtv;
        UINT TexturedSceneSrvOffset = 0;
        std::array<ComPtr<ID3D12Resource>, kLightingEffectCount> EffectOutputs;
        std::array<bool, kLightingEffectCount> DispatchOutputs
        {
        };
        struct RayScene
        {
            ComPtr<ID3D12Resource> Acceleration;
            ComPtr<ID3D12Resource> Surfaces;
            RhiRaySurfaceLayout Layout;
            std::vector<RhiRayInstance> Instances;
        };
        std::shared_ptr<RayScene> RayCache;

        // Only CPU-written or replaced resources need separate storage. All GPU-only
        // writes run in order on the same direct queue, including in-place refits.
        struct FrameSlot
        {
            ComPtr<ID3D12Resource> SurfaceMaterials;
            ComPtr<ID3D12DescriptorHeap> GBufferSrv;
            ComPtr<ID3D12DescriptorHeap> TexturedSceneSrv;
            UINT TexturedSceneSrvCapacity = 0;
            ComPtr<ID3D12CommandAllocator> Allocator;
            ComPtr<ID3D12GraphicsCommandList> Commands;
            D3d12GpuTimer GpuTimer;
            ComPtr<ID3D12Resource> Palettes;
            std::vector<ComPtr<ID3D12Resource>> Temporary;
            std::vector<std::shared_ptr<const void>> Owners;
            std::shared_ptr<RayScene> Rays;

            void Retain(const RhiDrawCommand& draw)
            {
                Owners.push_back(draw.Pipeline);
                if (draw.Texture)
                {
                    Owners.push_back(draw.Texture);
                }
                if (draw.RayTransparency)
                {
                    Owners.push_back(draw.RayTransparency);
                }
            }

            void Release()
            {
                Temporary.clear();
                Owners.clear();
                Rays.reset();
            }
        };

        static constexpr uint32_t kFrameSlots = 2;
        static constexpr uint32_t kSubmissionLimit = 2;
        static_assert(kSubmissionLimit > 0 && kSubmissionLimit <= kFrameSlots);
        std::vector<FrameSlot> Slots;
        FrameSlot* Active = nullptr;
        uint64_t Retired = 0;
        bool SignalPending = false;

        ComPtr<ID3D12Resource> OffscreenColor;
        ComPtr<ID3D12Resource> Readback;
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT ReadbackLayout;
        UINT64 ReadbackSize = 0;
        std::array<ComPtr<ID3D12Resource>, 2> Buffers;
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
            std::span<const RhiDrawCommand> commands, const RhiFramePasses& scene);
        void CreateDepthMap();
        void BindDepthMap();
        void RecordDepthMap(const RhiDepthMapPass& pass);
        void CreateGBuffer();
        void PrepareDescriptors();
        ComPtr<ID3D12Resource> CreateSampledColor(DXGI_FORMAT format, D3D12_RESOURCE_FLAGS flags,
            const D3D12_CLEAR_VALUE* clear = nullptr);
        D3D12_CPU_DESCRIPTOR_HANDLE GetFrameDescriptor(UINT index) const;
        D3D12_GPU_DESCRIPTOR_HANDLE GetFrameGpuDescriptor(UINT index) const;
        void PrepareEffectTarget(std::size_t effect, bool dispatch);
        void RecordRayDispatch(std::span<const RhiDrawCommand> draws, const RayScene& rayScene);
        std::size_t RecordFanUpdates(const RhiVertexUpdate& job, std::byte* data, D3D12_GPU_VIRTUAL_ADDRESS address);
        void RecordDeformations(const RhiFramePasses& scene, std::vector<ComPtr<ID3D12Resource>>& temporary);
        void RecordSampledColor(ID3D12Resource* resource, D3D12_CPU_DESCRIPTOR_HANDLE target,
            std::span<const RhiDrawCommand> draws, const RayScene* rayScene = nullptr);
        void RecordLightingEffect(std::span<const RhiDrawCommand> draws,
            const RayScene* rayScene);
        void RecordGeometry(std::span<const RhiDrawCommand> geometry);
        void EncodeDraw(const RhiDrawCommand& draw,
            const RayScene* rayScene = nullptr);
        ComPtr<ID3D12Resource> BuildAcceleration(ID3D12GraphicsCommandList4* list,
            D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs,
            std::vector<ComPtr<ID3D12Resource>>& temporary, RhiPipeline::State* deformingMesh = nullptr);
        std::shared_ptr<RayScene> RecordRayScene(std::span<const RhiRayInstance> instances,
            std::span<const RhiVertexUpdate> updates,
            std::unordered_map<RhiPipeline::State*, ComPtr<ID3D12Resource>>& pendingMeshes,
            std::vector<ComPtr<ID3D12Resource>>& temporary);
        std::vector<uint8_t> ReadPixels();

        void WaitUntil(uint64_t value)
        {
            if (Fence->GetCompletedValue() < value)
            {
                Check(Fence->SetEventOnCompletion(value, Event), "SetEventOnCompletion");
                if (WaitForSingleObject(Event, 10000) != WAIT_OBJECT_0 || Fence->GetCompletedValue() < value)
                {
                    throw std::runtime_error("Timed out waiting for Direct3D 12 frame work.");
                }
            }
        }

        void RetireCompleted()
        {
            const auto completed = Fence->GetCompletedValue();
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
            while (Retired < FenceValue && Retired < completed)
            {
                auto& slot = Slots[Retired % Slots.size()];
                auto& timer = slot.GpuTimer;
                const auto releaseStart = timer.CpuNow();
                slot.Release();
                if (timer.IsRecording())
                {
                    timer.Sample().SlotReleaseMs = std::chrono::duration<double, std::milli>(
                        D3d12GpuTimer::Clock::now() - releaseStart).count();
                    // Synchronous offscreen frames publish once, after CPU pixel unpacking.
                    if (!IsOffscreen())
                    {
                        timer.Publish();
                    }
                }
                ++Retired;
            }
        }

        ~D3d12FrameTarget() noexcept
        {
            if (Fence && Event != nullptr)
            {
                try
                {
                    // A failed Signal after Execute cannot roll the queue back.
                    if (SignalPending)
                    {
                        Check(Device->GraphicsQueue->Signal(Fence.Get(), FenceValue), "Retry frame signal");
                    }
                    WaitUntil(FenceValue);
                    RetireCompleted();
                }
                catch (...)
                {
                    // Never release live GPU storage on a timeout. Device loss
                    // reports UINT64_MAX and does not require a successful signal.
                    while (Fence->GetCompletedValue() < FenceValue)
                    {
                        if (SignalPending && SUCCEEDED(Device->GraphicsQueue->Signal(Fence.Get(), FenceValue)))
                        {
                            SignalPending = false;
                        }
                        Sleep(1);
                    }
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

        void ResizeOffscreen(uint32_t width, uint32_t height, const std::array<float, 4>& color)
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
            const D3D12_CLEAR_VALUE clear
            {
                .Format = colorDesc.Format,
                .Color =
                {
                    color[0], color[1], color[2], color[3],
                },
            };
            Check(Device->Device->CreateCommittedResource(&gpuHeap, D3D12_HEAP_FLAG_NONE, &colorDesc,
                D3D12_RESOURCE_STATE_COPY_SOURCE, &clear, IID_PPV_ARGS(OffscreenColor.ReleaseAndGetAddressOf())),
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

        void Resize(uint32_t width, uint32_t height, const std::array<float, 4>& color)
        {
            check(Retired == FenceValue);
            DepthMap.Reset();
            GBuffer.Reset();
            for (auto& output : EffectOutputs)
            {
                output.Reset();
            }
            Width = 0;
            Height = 0;
            if (IsOffscreen())
            {
                ResizeOffscreen(width, height, color);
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
        Slots.resize(IsOffscreen() ? 1 : kFrameSlots);
        for (auto& slot : Slots)
        {
            Check(native->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                IID_PPV_ARGS(&slot.Allocator)), "CreateCommandAllocator");
            Check(native->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, slot.Allocator.Get(),
                nullptr, IID_PPV_ARGS(&slot.Commands)), "CreateCommandList");
            Check(slot.Commands->Close(), "Close initial command list");
        }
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

    ComPtr<ID3D12Resource> D3d12FrameTarget::CreateSampledColor(DXGI_FORMAT format, D3D12_RESOURCE_FLAGS flags,
        const D3D12_CLEAR_VALUE* clear)
    {
        auto* native = Device->Device.Get();
        const D3D12_HEAP_PROPERTIES heap
        {
            .Type = D3D12_HEAP_TYPE_DEFAULT,
        };
        const D3D12_RESOURCE_DESC texture
        {
            .Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D,
            .Width = Width,
            .Height = Height,
            .DepthOrArraySize = 1,
            .MipLevels = 1,
            .Format = format,
            .SampleDesc =
            {
                .Count = 1,
            },
            .Flags = flags,
        };
        ComPtr<ID3D12Resource> result;
        Check(native->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &texture,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
            clear,
            IID_PPV_ARGS(&result)), "Create sampled color attachment");
        return result;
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
        Check(native->CreateDescriptorHeap(&dsvHeap, IID_PPV_ARGS(DepthMapDsv.ReleaseAndGetAddressOf())),
            "Create depth map DSV heap");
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
        native->CreateDepthStencilView(DepthMap.Get(), &dsv, DepthMapDsv->GetCPUDescriptorHandleForHeapStart());
    }

    void D3d12FrameTarget::BindDepthMap()
    {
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
        Device->Device->CreateShaderResourceView(DepthMap.Get(), &srv, GetFrameDescriptor(d3d12::kShadowMapSrv));
    }

    void D3d12FrameTarget::RecordDepthMap(const RhiDepthMapPass& pass)
    {
        auto barrier = Transition(DepthMap.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_DEPTH_WRITE);
        Active->Commands->ResourceBarrier(1, &barrier);
        const auto depth = DepthMapDsv->GetCPUDescriptorHandleForHeapStart();
        Active->Commands->ClearDepthStencilView(depth, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
        Active->Commands->OMSetRenderTargets(0, nullptr, FALSE, &depth);
        for (const auto& draw : pass.Commands)
        {
            EncodeDraw(draw);
        }
        std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
        Active->Commands->ResourceBarrier(1, &barrier);
    }

    void D3d12FrameTarget::CreateGBuffer()
    {
        auto* native = Device->Device.Get();
        const D3D12_DESCRIPTOR_HEAP_DESC rtv
        {
            .Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV,
            .NumDescriptors = 1 + kLightingEffectCount,
        };
        Check(native->CreateDescriptorHeap(&rtv, IID_PPV_ARGS(GBufferRtv.ReleaseAndGetAddressOf())),
            "Create G-buffer RTV heap");
        const D3D12_CLEAR_VALUE clear
        {
            .Format = DXGI_FORMAT_R32G32B32A32_FLOAT,
            .Color =
            {
                0.0f, 0.0f, 0.0f, -1.0f,
            },
        };
        GBuffer = CreateSampledColor(clear.Format, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, &clear);
        native->CreateRenderTargetView(GBuffer.Get(), nullptr, GBufferRtv->GetCPUDescriptorHandleForHeapStart());
    }

    void D3d12FrameTarget::PrepareDescriptors()
    {
        auto* native = Device->Device.Get();
        if (!Active->GBufferSrv)
        {
            const D3D12_DESCRIPTOR_HEAP_DESC srv
            {
                .Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,
                .NumDescriptors = d3d12::kFrameDescriptorCount,
                .Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,
            };
            Check(native->CreateDescriptorHeap(&srv, IID_PPV_ARGS(Active->GBufferSrv.ReleaseAndGetAddressOf())),
                "Create G-buffer SRV heap");
        }
        native->CreateShaderResourceView(GBuffer.Get(), nullptr, GetFrameDescriptor(d3d12::kGeometrySrv));
    }

    D3D12_CPU_DESCRIPTOR_HANDLE D3d12FrameTarget::GetFrameDescriptor(UINT index) const
    {
        auto handle = Active->GBufferSrv->GetCPUDescriptorHandleForHeapStart();
        handle.ptr += static_cast<SIZE_T>(index) * Device->Device->GetDescriptorHandleIncrementSize(
            D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        return handle;
    }

    D3D12_GPU_DESCRIPTOR_HANDLE D3d12FrameTarget::GetFrameGpuDescriptor(UINT index) const
    {
        auto handle = Active->GBufferSrv->GetGPUDescriptorHandleForHeapStart();
        handle.ptr += static_cast<UINT64>(index) * Device->Device->GetDescriptorHandleIncrementSize(
            D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        return handle;
    }

    void D3d12FrameTarget::PrepareEffectTarget(std::size_t effect, bool dispatch)
    {
        auto* native = Device->Device.Get();
        auto& output = EffectOutputs[effect];
        if (!output || DispatchOutputs[effect] != dispatch)
        {
            const auto format = dispatch ? DXGI_FORMAT_R32G32B32A32_FLOAT :
                d3d12::LightingEffectFormat(static_cast<RhiLightingEffect>(effect + 1));
            output = CreateSampledColor(format, dispatch ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS :
                D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
            DispatchOutputs[effect] = dispatch;
        }
        Active->Temporary.push_back(output);
        native->CreateShaderResourceView(output.Get(), nullptr, GetFrameDescriptor(d3d12::kEffectSrvs[effect]));
        if (dispatch)
        {
            const auto tableIndex = d3d12::kDispatchTable + 2 * static_cast<UINT>(effect);
            native->CreateShaderResourceView(GBuffer.Get(), nullptr, GetFrameDescriptor(tableIndex));
            native->CreateUnorderedAccessView(output.Get(), nullptr, nullptr, GetFrameDescriptor(tableIndex + 1));
        }
        else
        {
            auto target = GBufferRtv->GetCPUDescriptorHandleForHeapStart();
            target.ptr += (effect + 1) * native->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            native->CreateRenderTargetView(output.Get(), nullptr, target);
        }
        native->CreateShaderResourceView(GBuffer.Get(), nullptr, GetFrameDescriptor(d3d12::kGeometryWithVisibilitySrv));
    }

    void D3d12FrameTarget::RecordRayDispatch(std::span<const RhiDrawCommand> draws, const RayScene& rayScene)
    {
        const auto effect = LightingEffectIndex(draws.front().Pipeline->m_lightingEffect);

        ComPtr<ID3D12GraphicsCommandList4> list;
        Check(Active->Commands.As(&list), "Get DXR command list");
        std::array<D3D12_RESOURCE_BARRIER, 4> barrierStorage
        {
            Transition(GBuffer.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
            Transition(EffectOutputs[effect].Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
        };
        const auto& rayColors = draws.front().Texture;
        if (rayColors)
        {
            barrierStorage[2] = Transition(rayColors->m_state->Texture.Get(),
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        }
        const auto& transparency = draws.front().RayTransparency;
        const bool separateScene = transparency && transparency->SceneColor != rayColors;
        if (separateScene)
        {
            barrierStorage[3] = Transition(transparency->SceneColor->m_state->Texture.Get(),
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        }
        const auto barriers = std::span(barrierStorage).first(separateScene ? 4u : rayColors ? 3u : 2u);
        list->ResourceBarrier(static_cast<UINT>(barriers.size()), barriers.data());

        ID3D12DescriptorHeap* heaps[]
        {
            Active->GBufferSrv.Get(),
        };
        list->SetDescriptorHeaps(static_cast<UINT>(std::size(heaps)), heaps);
        for (const auto& draw : draws)
        {
            Active->Retain(draw);
            const auto& pipeline = *draw.Pipeline->m_state;
            list->SetPipelineState1(pipeline.RayPipeline.Get());
            list->SetComputeRootSignature(pipeline.RootSignature.Get());
            list->SetComputeRoot32BitConstants(0, draw.ConstantCount, draw.Constants.data(), 0);
            list->SetComputeRootDescriptorTable(1, GetFrameGpuDescriptor(d3d12::kDispatchTable + 2 * static_cast<UINT>(effect)));
            list->SetComputeRootShaderResourceView(2, rayScene.Acceleration->GetGPUVirtualAddress());
            list->SetComputeRootShaderResourceView(3, rayScene.Surfaces->GetGPUVirtualAddress());
            list->SetComputeRootDescriptorTable(4, GetFrameGpuDescriptor(d3d12::kRayBaseColorSrv));
            list->SetComputeRootShaderResourceView(5, Active->SurfaceMaterials->GetGPUVirtualAddress());

            const auto table = pipeline.ShaderTable->GetGPUVirtualAddress();
            const D3D12_DISPATCH_RAYS_DESC dispatch
            {
                .RayGenerationShaderRecord =
                {
                    .StartAddress = table,
                    .SizeInBytes = D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES,
                },
                .MissShaderTable =
                {
                    .StartAddress = table + d3d12::kShaderTableStride,
                    .SizeInBytes = D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES,
                    .StrideInBytes = D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES,
                },
                .HitGroupTable =
                {
                    .StartAddress = table + 2 * d3d12::kShaderTableStride,
                    .SizeInBytes = D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES,
                    .StrideInBytes = D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES,
                },
                .Width = draw.Viewport.Width,
                .Height = draw.Viewport.Height,
                .Depth = 1,
            };
            list->DispatchRays(&dispatch);
        }
        for (auto& barrier : barriers)
        {
            std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
        }
        list->ResourceBarrier(static_cast<UINT>(barriers.size()), barriers.data());
    }

    void D3d12FrameTarget::RecordLightingEffect(std::span<const RhiDrawCommand> draws,
        const RayScene* rayScene)
    {
        const auto effect = LightingEffectIndex(draws.front().Pipeline->m_lightingEffect);
        auto target = GBufferRtv->GetCPUDescriptorHandleForHeapStart();
        target.ptr += (effect + 1) * Device->Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        RecordSampledColor(EffectOutputs[effect].Get(), target, draws, rayScene);
    }

    void D3d12FrameTarget::RecordSampledColor(ID3D12Resource* resource, D3D12_CPU_DESCRIPTOR_HANDLE target,
        std::span<const RhiDrawCommand> draws, const RayScene* rayScene)
    {
        D3D12_RESOURCE_BARRIER barrier
        {
            .Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION,
            .Transition =
            {
                .pResource = resource,
                .Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                .StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                .StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET,
            },
        };
        Active->Commands->ResourceBarrier(1, &barrier);
        Active->Commands->OMSetRenderTargets(1, &target, FALSE, nullptr);
        for (const auto& draw : draws)
        {
            EncodeDraw(draw, rayScene);
        }
        std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
        Active->Commands->ResourceBarrier(1, &barrier);
    }

    void D3d12FrameTarget::RecordGeometry(std::span<const RhiDrawCommand> geometry)
    {
        D3D12_RESOURCE_BARRIER barrier
        {
            .Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION,
            .Transition =
            {
                .pResource = GBuffer.Get(),
                .Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                .StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                .StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET,
            },
        };
        Active->Commands->ResourceBarrier(1, &barrier);
        const auto target = GBufferRtv->GetCPUDescriptorHandleForHeapStart();
        const auto depth = DsvHeap->GetCPUDescriptorHandleForHeapStart();
        constexpr float kEmptyPixel[]
        {
            0.0f, 0.0f, 0.0f, -1.0f,
        };
        Active->Commands->ClearRenderTargetView(target, kEmptyPixel, 0, nullptr);
        Active->Commands->ClearDepthStencilView(depth, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
        Active->Commands->OMSetRenderTargets(1, &target, FALSE, &depth);
        for (const auto& draw : geometry)
        {
            EncodeDraw(draw);
        }
        std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
        Active->Commands->ResourceBarrier(1, &barrier);
    }

    ComPtr<ID3D12Resource> D3d12FrameTarget::BuildAcceleration(ID3D12GraphicsCommandList4* list,
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs,
        std::vector<ComPtr<ID3D12Resource>>& temporary, RhiPipeline::State* deformingMesh)
    {
        auto* device = Device->RayDevice.Get();
        ComPtr<ID3D12Resource> result;
        D3D12_GPU_VIRTUAL_ADDRESS scratch = 0;
        const bool update = deformingMesh && deformingMesh->RayGeometry;
        if (deformingMesh)
        {
            inputs.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE;
        }
        if (update)
        {
            inputs.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE;
            // Prior dispatches read the BLAS and the prior refit wrote scratch.
            const D3D12_RESOURCE_BARRIER reuse[]
            {
                UnorderedAccessBarrier(deformingMesh->RayGeometry.Get()),
                UnorderedAccessBarrier(deformingMesh->RayUpdateScratch.Get()),
            };
            list->ResourceBarrier(2, reuse);
            result = deformingMesh->RayGeometry;
            scratch = deformingMesh->RayUpdateScratch->GetGPUVirtualAddress();
        }
        else
        {
            D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info
            {
            };
            device->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &info);
            if (info.ResultDataMaxSizeInBytes == 0 || info.ScratchDataSizeInBytes == 0)
            {
                throw std::runtime_error("Invalid ray tracing acceleration structure build sizes.");
            }

            result = CreateRayBuffer(device, info.ResultDataMaxSizeInBytes, D3D12_HEAP_TYPE_DEFAULT,
                D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
            temporary.push_back(CreateRayBuffer(device, info.ScratchDataSizeInBytes, D3D12_HEAP_TYPE_DEFAULT,
                D3D12_RESOURCE_STATE_UNORDERED_ACCESS));
            scratch = temporary.back()->GetGPUVirtualAddress();
            if (deformingMesh)
            {
                const auto updateSize = std::max<UINT64>(info.UpdateScratchDataSizeInBytes,
                    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT);
                deformingMesh->RayUpdateScratch = CreateRayBuffer(device, updateSize, D3D12_HEAP_TYPE_DEFAULT,
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            }
        }

        const auto address = result->GetGPUVirtualAddress();
        const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC build
        {
            .DestAccelerationStructureData = address,
            .Inputs = inputs,
            .SourceAccelerationStructureData = update ? address : 0,
            .ScratchAccelerationStructureData = scratch,
        };
        list->BuildRaytracingAccelerationStructure(&build, 0, nullptr);
        return result;
    }

    std::shared_ptr<D3d12FrameTarget::RayScene> D3d12FrameTarget::RecordRayScene(std::span<const RhiRayInstance> instances,
        std::span<const RhiVertexUpdate> updates,
        std::unordered_map<RhiPipeline::State*, ComPtr<ID3D12Resource>>& pendingMeshes,
        std::vector<ComPtr<ID3D12Resource>>& temporary)
    {
        if (instances.empty())
        {
            return nullptr;
        }
        if (RayCache && std::ranges::equal(RayCache->Instances, instances) &&
            std::ranges::none_of(instances, [](const auto& instance)
            {
                return instance.Geometry->m_state->RayGeometryDirty;
            }))
        {
            return RayCache;
        }

        ComPtr<ID3D12GraphicsCommandList4> list;
        Check(Active->Commands.As(&list), "Get DXR command list");
        std::vector<D3D12_RAYTRACING_INSTANCE_DESC> nativeInstances(instances.size());
        std::vector<D3D12_RESOURCE_BARRIER> meshBarriers;
        for (std::size_t index = 0; index < instances.size(); ++index)
        {
            auto& source = instances[index];
            auto& mesh = *source.Geometry->m_state;
            auto acceleration = mesh.RayGeometry;
            if (!acceleration || mesh.RayGeometryDirty)
            {
                auto& pending = pendingMeshes[&mesh];
                if (!pending)
                {
                    if (meshBarriers.empty())
                    {
                        Active->GpuTimer.Start(Active->Commands.Get(), RhiGpuPass::BottomLevel);
                    }
                    const D3D12_RAYTRACING_GEOMETRY_DESC geometry
                    {
                        .Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES,
                        .Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE,
                        .Triangles =
                        {
                            .VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT,
                            .VertexCount = source.Geometry->m_vertexCount,
                            .VertexBuffer =
                            {
                                .StartAddress = mesh.VertexView.BufferLocation,
                                .StrideInBytes = mesh.VertexView.StrideInBytes,
                            },
                        },
                    };
                    const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS input
                    {
                        .Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL,
                        .Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE,
                        .NumDescs = 1,
                        .DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY,
                        .pGeometryDescs = &geometry,
                    };
                    const bool updatable = source.Geometry->m_dynamic || source.Geometry->m_skinPaletteBytes != 0;
                    pending = BuildAcceleration(list.Get(), input, temporary, updatable ? &mesh : nullptr);
                    if (source.Geometry->m_dynamic)
                    {
                        Active->GpuTimer.RecordDynamicBlas(mesh.RayGeometry != nullptr);
                    }
                    else if (!updatable)
                    {
                        Active->GpuTimer.RecordStaticBlas(mesh.VertexView.SizeInBytes);
                    }
                    meshBarriers.push_back(UnorderedAccessBarrier(pending.Get()));
                }
                acceleration = pending;
            }

            auto& instance = nativeInstances[index];
            std::memcpy(instance.Transform, source.Transform.data(), sizeof(instance.Transform));
            instance.InstanceID = static_cast<UINT>(index);
            instance.InstanceMask = source.Mask;
            instance.AccelerationStructure = acceleration->GetGPUVirtualAddress();
        }

        // Independent BLAS builds use separate scratch buffers. The TLAS is their first consumer.
        if (!meshBarriers.empty())
        {
            list->ResourceBarrier(static_cast<UINT>(meshBarriers.size()), meshBarriers.data());
            Active->GpuTimer.End(Active->Commands.Get(), RhiGpuPass::BottomLevel);
        }

        const auto size = nativeInstances.size() * sizeof(D3D12_RAYTRACING_INSTANCE_DESC);
        auto upload = CreateRayBuffer(Device->RayDevice.Get(), size, D3D12_HEAP_TYPE_UPLOAD,
            D3D12_RESOURCE_STATE_GENERIC_READ);
        const D3D12_RANGE noReads
        {
        };
        void* mapped = nullptr;
        Check(upload->Map(0, &noReads, &mapped), "Map ray instances");
        std::memcpy(mapped, nativeInstances.data(), size);
        upload->Unmap(0, nullptr);
        const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS input
        {
            .Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL,
            .Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE,
            .NumDescs = static_cast<UINT>(instances.size()),
            .DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY,
            .InstanceDescs = upload->GetGPUVirtualAddress(),
        };
        temporary.push_back(std::move(upload));
        auto result = std::make_shared<RayScene>();
        const auto buildStart = Active->GpuTimer.CpuNow();
        const RhiRaySurfaceLayout empty;
        auto surfaces = BuildRaySurfaceUpdate(instances, RayCache ? RayCache->Layout : empty);
        result->Layout = std::move(surfaces.Layout);
        Active->GpuTimer.EndCpu(RhiCpuPass::RaySurfaceBuild, buildStart);
        const auto uploadStart = Active->GpuTimer.CpuNow();
        const auto uploadBytes = surfaces.Rows.size() * sizeof(RhiRaySurfaceRow);
        auto surfaceUpload = CreateRayBuffer(Device->RayDevice.Get(), uploadBytes, D3D12_HEAP_TYPE_UPLOAD,
            D3D12_RESOURCE_STATE_GENERIC_READ);
        Check(surfaceUpload->Map(0, &noReads, &mapped), "Map ray surface table");
        std::memcpy(mapped, surfaces.Rows.data(), uploadBytes);
        surfaceUpload->Unmap(0, nullptr);
        Active->GpuTimer.RecordSurfaceUpload(uploadBytes, uploadBytes - surfaces.Uploads.front().Count * sizeof(RhiRaySurfaceRow),
            surfaces.RowCount, surfaces.Rebuild);

        // Queue order and the read-to-copy transition protect previous readers.
        constexpr auto kSurfaceRead = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE |
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        const auto surfaceBytes = surfaces.RowCount * sizeof(RhiRaySurfaceRow);
        Active->GpuTimer.Start(Active->Commands.Get(), RhiGpuPass::RaySurfaceCopy);
        if (surfaces.Rebuild == RaySurfaceRebuild::NotRequired)
        {
            result->Surfaces = RayCache->Surfaces;
            check(result->Surfaces->GetDesc().Width == surfaceBytes);
            const auto writable = Transition(result->Surfaces.Get(), kSurfaceRead, D3D12_RESOURCE_STATE_COPY_DEST);
            list->ResourceBarrier(1, &writable);
        }
        else
        {
            result->Surfaces = CreateRayBuffer(Device->RayDevice.Get(), surfaceBytes,
                D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST);
        }

        for (const auto& range : surfaces.Uploads)
        {
            list->CopyBufferRegion(result->Surfaces.Get(), range.Destination * sizeof(RhiRaySurfaceRow),
                surfaceUpload.Get(), range.Source * sizeof(RhiRaySurfaceRow), range.Count * sizeof(RhiRaySurfaceRow));
        }
        for (const auto& copy : surfaces.SkinNormals)
        {
            const auto copyRows = [&](uint32_t first, uint32_t count)
            {
                list->CopyBufferRegion(result->Surfaces.Get(), (copy.DestinationRow + first) * sizeof(RhiRaySurfaceRow),
                    copy.Geometry->m_state->VertexBuffer.Get(),
                    copy.VertexCount * sizeof(RhiVertex) + first * sizeof(RhiRaySurfaceRow),
                    count * sizeof(RhiRaySurfaceRow));
            };
            if (copy.Geometry->m_dynamic && copy.ResidentRevision)
            {
                if (copy.Revision == copy.ResidentRevision)
                {
                    continue;
                }
                // A different target or raster-only frame may have advanced the
                // vertex buffer independently of this target's ray table.
                if (copy.ResidentRevision == copy.Geometry->GetUploadedRevision())
                {
                    const auto found = std::ranges::find_if(updates, [&](const auto& update)
                    {
                        return update.Geometry.get() == copy.Geometry;
                    });
                    if (found != updates.end())
                    {
                        for (const auto range : found->Ranges)
                        {
                            copyRows(range.First, range.Count);
                        }
                        continue;
                    }
                }
            }
            copyRows(0, copy.VertexCount);
        }

        const auto readable = Transition(result->Surfaces.Get(), D3D12_RESOURCE_STATE_COPY_DEST, kSurfaceRead);
        list->ResourceBarrier(1, &readable);
        Active->GpuTimer.End(Active->Commands.Get(), RhiGpuPass::RaySurfaceCopy);
        temporary.push_back(std::move(surfaceUpload));

        Active->GpuTimer.EndCpu(RhiCpuPass::RaySurfaceUpload, uploadStart);
        Active->GpuTimer.Start(Active->Commands.Get(), RhiGpuPass::TopLevel);
        result->Acceleration = BuildAcceleration(list.Get(), input, temporary);
        const auto barrier = UnorderedAccessBarrier(result->Acceleration.Get());
        list->ResourceBarrier(1, &barrier);
        Active->GpuTimer.End(Active->Commands.Get(), RhiGpuPass::TopLevel);
        result->Instances.assign(instances.begin(), instances.end());
        return result;
    }

    std::size_t D3d12FrameTarget::RecordFanUpdates(const RhiVertexUpdate& job, std::byte* data,
        D3D12_GPU_VIRTUAL_ADDRESS address)
    {
        const auto count = static_cast<uint32_t>(job.Edits.size());
        auto* normals = data + count * 16u;
        uint32_t shared = 0;
        uint32_t local = count;
        for (const auto& edit : job.Edits)
        {
            // Pack shared heads first and append only their cross-section normals.
            const auto index = edit.SharedNormal ? shared++ : --local;
            std::memcpy(data + index * 16u, &edit.FirstCorner, 4);
            std::memcpy(data + index * 16u + 4u, edit.Position.data(), 12);
            if (edit.SharedNormal)
            {
                std::memcpy(normals + index * 12u, edit.SharedNormal->data(), 12);
            }
        }

        auto& mesh = *job.Geometry->m_state;
        auto* buffer = mesh.VertexBuffer.Get();
        auto barrier = Transition(buffer, d3d12::kSkinnedVertexReadState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        Active->Commands->ResourceBarrier(1, &barrier);
        Active->Commands->SetPipelineState(mesh.DeformationPipeline.Get());
        Active->Commands->SetComputeRootSignature(mesh.DeformationRoot.Get());
        Active->Commands->SetComputeRootShaderResourceView(1, address);
        Active->Commands->SetComputeRootUnorderedAccessView(3, buffer->GetGPUVirtualAddress());
        const auto groups = (count + kSkinningGroupSize - 1) / kSkinningGroupSize;
        const auto dispatch = [&](uint32_t normalsPass)
        {
            const uint32_t constants[] = {job.Geometry->m_vertexCount, count, shared, normalsPass};
            Active->Commands->SetComputeRoot32BitConstants(0, 4, constants, 0);
            Active->Commands->Dispatch(std::min(groups, kSkinningMaxGroupsX),
                (groups + kSkinningMaxGroupsX - 1) / kSkinningMaxGroupsX, 1);
        };
        if (job.PositionsChanged)
        {
            dispatch(0);
            const auto positionsReady = UnorderedAccessBarrier(buffer);
            Active->Commands->ResourceBarrier(1, &positionsReady);
        }
        dispatch(1);
        std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
        Active->Commands->ResourceBarrier(1, &barrier);
        return count * 16u + shared * 12u;
    }

    void D3d12FrameTarget::RecordDeformations(const RhiFramePasses& scene,
        std::vector<ComPtr<ID3D12Resource>>& temporary)
    {
        bool deforming = !scene.VertexUpdates.empty();
        if (deforming)
        {
            Active->GpuTimer.Start(Active->Commands.Get(), RhiGpuPass::Deformation);
            // One staging allocation across all sections; keep it until the queue fence.
            std::size_t bytes = 0;
            for (const auto& job : scene.VertexUpdates)
            {
                bytes += job.Vertices.size() * (sizeof(RhiVertex) + sizeof(RhiRaySurfaceRow));
                bytes += job.Geometry->m_state->DynamicLinks.size() * sizeof(uint32_t);
                bytes += job.Edits.size() * 28u; // Worst case, all heads are shared.
            }
            auto upload = CreateRayBuffer(Device->Device.Get(), bytes, D3D12_HEAP_TYPE_UPLOAD,
                D3D12_RESOURCE_STATE_GENERIC_READ);
            const D3D12_RANGE noReads
            {
            };
            void* mapped = nullptr;
            Check(upload->Map(0, &noReads, &mapped), "Map dynamic mesh updates");
            auto* data = static_cast<std::byte*>(mapped);
            std::size_t offset = 0;
            for (const auto& job : scene.VertexUpdates)
            {
                Active->Owners.push_back(job.Geometry);
                auto& mesh = *job.Geometry->m_state;
                mesh.RayGeometryDirty |= job.PositionsChanged;
                if (!job.Edits.empty())
                {
                    const auto written = RecordFanUpdates(job, data + offset, upload->GetGPUVirtualAddress() + offset);
                    Active->GpuTimer.RecordDynamicUpload(written, false, static_cast<uint32_t>(job.Edits.size()));
                    offset += written;
                    continue;
                }
                auto* buffer = mesh.VertexBuffer.Get();
                auto barrier = Transition(buffer, d3d12::kSkinnedVertexReadState, D3D12_RESOURCE_STATE_COPY_DEST);
                Active->Commands->ResourceBarrier(1, &barrier);
                const auto vertices = std::span(job.Vertices);
                const auto normals = offset + vertices.size_bytes();
                std::memcpy(data + offset, vertices.data(), vertices.size_bytes());
                for (std::size_t i = 0; i < vertices.size(); ++i)
                {
                    const auto& n = vertices[i].Normal;
                    const RhiRaySurfaceRow row
                    {
                        n[0], n[1], n[2], 0.0f,
                    };
                    std::memcpy(data + normals + i * sizeof(row), &row, sizeof(row));
                }

                std::size_t source = 0;
                for (const auto range : job.Ranges)
                {
                    Active->Commands->CopyBufferRegion(buffer, range.First * sizeof(RhiVertex),
                        upload.Get(), offset + source * sizeof(RhiVertex), range.Count * sizeof(RhiVertex));
                    Active->Commands->CopyBufferRegion(buffer, mesh.VertexView.SizeInBytes + range.First * sizeof(RhiRaySurfaceRow),
                        upload.Get(), normals + source * sizeof(RhiRaySurfaceRow), range.Count * sizeof(RhiRaySurfaceRow));
                    source += range.Count;
                }
                auto end = normals + vertices.size() * sizeof(RhiRaySurfaceRow);
                if (!mesh.DynamicLinks.empty())
                {
                    const auto linkBytes = mesh.DynamicLinks.size() * sizeof(uint32_t);
                    std::memcpy(data + end, mesh.DynamicLinks.data(), linkBytes);
                    Active->Commands->CopyBufferRegion(buffer, end - offset, upload.Get(), end, linkBytes);
                    end += linkBytes;
                }
                Active->GpuTimer.RecordDynamicUpload(end - offset, !job.Geometry->GetUploadedRevision());
                offset = end;
                std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
                Active->Commands->ResourceBarrier(1, &barrier);
            }
            upload->Unmap(0, nullptr);
            temporary.push_back(std::move(upload));
        }

        // One upload buffer per slot, with a distinct aligned range per changed pose.
        constexpr auto paletteSize = [](const RhiSkinningJob& job)
        {
            return (job.Palette.size_bytes() + 15) & ~std::size_t(15);
        };
        std::size_t paletteBytes = 0;
        for (const auto& job : scene.Skinning)
        {
            if (job.Geometry->m_state->SkinRevision != job.Revision)
            {
                paletteBytes += paletteSize(job);
            }
        }
        auto& palettes = Active->Palettes;
        if (paletteBytes && (!palettes || palettes->GetDesc().Width < paletteBytes))
        {
            palettes = CreateRayBuffer(Device->Device.Get(), paletteBytes, D3D12_HEAP_TYPE_UPLOAD,
                D3D12_RESOURCE_STATE_GENERIC_READ);
        }

        std::size_t paletteOffset = 0;
        for (const auto& job : scene.Skinning)
        {
            auto& skin = *job.Geometry->m_state;
            if (skin.SkinRevision == job.Revision)
            {
                continue;
            }

            if (!deforming)
            {
                Active->GpuTimer.Start(Active->Commands.Get(), RhiGpuPass::Deformation);
                deforming = true;
            }
            Active->Owners.push_back(job.Geometry);
            if (skin.SkinSourceUpload)
            {
                temporary.push_back(skin.SkinSourceUpload);
                Active->Commands->CopyBufferRegion(skin.SkinVertices.Get(), 0, skin.SkinSourceUpload.Get(), 0,
                    job.Geometry->m_vertexCount * sizeof(RhiSkinVertex));
                const auto ready = Transition(skin.SkinVertices.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                Active->Commands->ResourceBarrier(1, &ready);
            }

            const D3D12_RANGE noReads
            {
            };
            void* mapped = nullptr;
            Check(palettes->Map(0, &noReads, &mapped), "Map skinning palette");
            std::memcpy(static_cast<std::byte*>(mapped) + paletteOffset, job.Palette.data(), job.Palette.size_bytes());
            palettes->Unmap(0, nullptr);

            const auto before = Transition(skin.VertexBuffer.Get(), d3d12::kSkinnedVertexReadState,
                D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            Active->Commands->ResourceBarrier(1, &before);
            const RhiSkinningConstants constants
            {
                .VertexCount = job.Geometry->m_vertexCount,
                .MaterialRow = job.MaterialRow,
                .HasPose = static_cast<uint32_t>(job.HasPose),
            };
            Active->Commands->SetPipelineState(skin.DeformationPipeline.Get());
            Active->Commands->SetComputeRootSignature(skin.DeformationRoot.Get());
            Active->Commands->SetComputeRoot32BitConstants(0, sizeof(constants) / sizeof(uint32_t), &constants, 0);
            Active->Commands->SetComputeRootShaderResourceView(1, skin.SkinVertices->GetGPUVirtualAddress());
            Active->Commands->SetComputeRootShaderResourceView(2, palettes->GetGPUVirtualAddress() + paletteOffset);
            paletteOffset += paletteSize(job);
            Active->Commands->SetComputeRootUnorderedAccessView(3, skin.VertexBuffer->GetGPUVirtualAddress());
            if (job.Geometry->m_usesSurfaceMaterials)
            {
                Active->Commands->SetComputeRootShaderResourceView(4, Active->SurfaceMaterials->GetGPUVirtualAddress());
            }
            const auto groups = (constants.VertexCount + kSkinningGroupSize - 1) / kSkinningGroupSize;
            Active->Commands->Dispatch(std::min(groups, kSkinningMaxGroupsX),
                (groups + kSkinningMaxGroupsX - 1) / kSkinningMaxGroupsX, 1);
            const auto after = Transition(skin.VertexBuffer.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                d3d12::kSkinnedVertexReadState);
            Active->Commands->ResourceBarrier(1, &after);
            skin.RayGeometryDirty = true;
        }
        if (deforming)
        {
            Active->GpuTimer.End(Active->Commands.Get(), RhiGpuPass::Deformation);
        }
    }

    void D3d12FrameTarget::EncodeDraw(const RhiDrawCommand& draw,
        const RayScene* rayScene)
    {
        Active->Retain(draw);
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
        Active->Commands->SetPipelineState(pipeline.Pipeline.Get());
        Active->Commands->SetGraphicsRootSignature(pipeline.RootSignature.Get());
        if (pipeline.MaterialRootIndex != UINT_MAX)
        {
            Active->Commands->SetGraphicsRootShaderResourceView(pipeline.MaterialRootIndex, Active->SurfaceMaterials->GetGPUVirtualAddress());
        }
        if (draw.ConstantCount != 0)
        {
            Active->Commands->SetGraphicsRoot32BitConstants(0, draw.ConstantCount, draw.Constants.data(), 0);
        }
        Active->Commands->RSSetViewports(1, &viewport);
        Active->Commands->RSSetScissorRects(1, &scissor);
        Active->Commands->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        if (pipeline.VertexBuffer)
        {
            Active->Commands->IASetVertexBuffers(0, 1, &pipeline.VertexView);
        }
        if (pipeline.TextureHeap)
        {
            ID3D12DescriptorHeap* heaps[]
            {
                pipeline.TextureHeap.Get(),
            };
            Active->Commands->SetDescriptorHeaps(1, heaps);
            Active->Commands->SetGraphicsRootDescriptorTable(1, heaps[0]->GetGPUDescriptorHandleForHeapStart());
        }
        if (draw.Texture && !draw.Pipeline->m_samplesGBuffer)
        {
            auto& texture = *draw.Texture->m_state;
            ID3D12DescriptorHeap* heaps[]
            {
                texture.Heap.Get(),
            };
            Active->Commands->SetDescriptorHeaps(1, heaps);
            Active->Commands->SetGraphicsRootDescriptorTable(1, texture.Heap->GetGPUDescriptorHandleForHeapStart());
        }
        const auto& colorTexture = draw.Texture ? draw.Texture : draw.Pipeline->m_textures[0];
        if (draw.Pipeline->m_samplesGBuffer && !draw.Pipeline->m_samplesRayScene && colorTexture)
        {
            auto* native = Device->Device.Get();
            const auto stride = native->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            auto cpu = Active->TexturedSceneSrv->GetCPUDescriptorHandleForHeapStart();
            auto gpu = Active->TexturedSceneSrv->GetGPUDescriptorHandleForHeapStart();
            cpu.ptr += static_cast<SIZE_T>(TexturedSceneSrvOffset) * stride;
            gpu.ptr += static_cast<UINT64>(TexturedSceneSrvOffset) * stride;
            native->CreateShaderResourceView(colorTexture->m_state->Texture.Get(), nullptr, cpu);
            cpu.ptr += stride;
            native->CreateShaderResourceView(GBuffer.Get(), nullptr, cpu);
            TexturedSceneSrvOffset += 2;

            ID3D12DescriptorHeap* heaps[]
            {
                Active->TexturedSceneSrv.Get(),
            };
            Active->Commands->SetDescriptorHeaps(1, heaps);
            Active->Commands->SetGraphicsRootDescriptorTable(1, gpu);
        }
        else if (draw.Pipeline->m_samplesGBuffer || draw.Pipeline->m_colorSource)
        {
            ID3D12DescriptorHeap* heaps[]
            {
                Active->GBufferSrv.Get(),
            };
            Active->Commands->SetDescriptorHeaps(1, heaps);
            auto descriptor = heaps[0]->GetGPUDescriptorHandleForHeapStart();
            if (draw.Pipeline->m_colorSource)
            {
                descriptor.ptr += d3d12::kEffectSrvs[LightingEffectIndex(*draw.Pipeline->m_colorSource)] *
                    Device->Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            }
            Active->Commands->SetGraphicsRootDescriptorTable(1, descriptor);
        }
        if (draw.Pipeline->m_samplesRayScene)
        {
            Active->Commands->SetGraphicsRootShaderResourceView(2, rayScene->Acceleration->GetGPUVirtualAddress());
            Active->Commands->SetGraphicsRootShaderResourceView(3, rayScene->Surfaces->GetGPUVirtualAddress());
            if (draw.Texture)
            {
                Active->Commands->SetGraphicsRootDescriptorTable(4, GetFrameGpuDescriptor(d3d12::kRayBaseColorSrv));
                if (draw.RayTransparency && draw.Pipeline->m_writesHdrSceneColor)
                {
                    const auto& extra = draw.RayTransparency->SurfaceConstants;
                    Active->Commands->SetGraphicsRoot32BitConstants(0, static_cast<UINT>(extra.size()), extra.data(), draw.ConstantCount);
                }
            }
        }
        Active->Commands->DrawInstanced(draw.VertexCount, 1, draw.FirstVertex, 0);
    }

    void D3d12FrameTarget::Submit(uint32_t width, uint32_t height,
        const std::array<float, 4>& color, std::span<const RhiDrawCommand> commands, const RhiFramePasses& scene)
    {
        if (SignalPending)
        {
            throw std::runtime_error("Cannot reuse a Direct3D 12 target after a failed fence signal.");
        }
        RetireCompleted();
        const bool offscreen = IsOffscreen();
        const bool resize = width != Width || height != Height;
        const auto slotFence = FenceValue < Slots.size() ? 0 : FenceValue - Slots.size() + 1;
        const auto required = resize ? FenceValue : slotFence;
        const bool blocked = required > Retired;
        const auto waitStart = D3d12GpuTimer::Clock::now();
        if (blocked)
        {
            WaitUntil(required);
            RetireCompleted();
        }

        check(FenceValue - Retired < Slots.size());
        Active = &Slots[FenceValue % Slots.size()];
        Active->Release(); // Also discard any previously aborted recording.
        auto& timer = Active->GpuTimer;
        const auto waitEnd = D3d12GpuTimer::Clock::now();
        timer.Begin(Device->Device.Get(), Device->GraphicsQueue.Get(), scene.Profiler, FenceValue + 1, scene.Timeline);
        auto& sample = timer.Sample();
        if (timer.IsRecording())
        {
            sample.Preparation = scene.Preparation;
        }
        sample.CpuMilliseconds[CpuPassIndex(RhiCpuPass::FenceWait)] = 0.0;
        if (blocked)
        {
            sample.WaitFence = required;
            sample.WaitReason = resize ? RhiFenceWait::Resize : RhiFenceWait::SlotReuse;
            sample.CpuMilliseconds[CpuPassIndex(RhiCpuPass::FenceWait)] =
                std::chrono::duration<double, std::milli>(waitEnd - waitStart).count();
        }
        timer.Mark(&RhiFrameTimeline::EncodeStart);
        const auto encodeStart = timer.CpuNow();
        if (resize)
        {
            Resize(width, height, color);
        }

        if (scene.UsesGBuffer && !GBuffer)
        {
            CreateGBuffer();
        }
        if (!scene.SurfaceMaterials.empty())
        {
            const auto bytes = scene.SurfaceMaterials.size() * sizeof(RhiRaySurfaceRow);
            if (!Active->SurfaceMaterials || Active->SurfaceMaterials->GetDesc().Width < bytes)
            {
                Active->SurfaceMaterials = CreateRayBuffer(Device->Device.Get(), bytes, D3D12_HEAP_TYPE_UPLOAD,
                    D3D12_RESOURCE_STATE_GENERIC_READ);
            }
            const D3D12_RANGE noReads{};
            void* mapped = nullptr;
            Check(Active->SurfaceMaterials->Map(0, &noReads, &mapped), "Map surface materials");
            std::memcpy(mapped, scene.SurfaceMaterials.data(), bytes);
            Active->SurfaceMaterials->Unmap(0, nullptr);
        }
        const auto textured = [](const RhiDrawCommand& draw)
        {
            return draw.Pipeline->m_samplesGBuffer && !draw.Pipeline->m_samplesRayScene &&
                (draw.Texture || draw.Pipeline->m_textures[0]);
        };
        auto texturedSceneDraws = std::ranges::count_if(commands, textured);
        const auto opaqueScenePasses = scene.GetOpaqueScenePasses();
        for (const auto& pass : opaqueScenePasses)
        {
            texturedSceneDraws += std::ranges::count_if(pass.Commands, textured);
        }
        TexturedSceneSrvOffset = 0;
        if (texturedSceneDraws > Active->TexturedSceneSrvCapacity / 2)
        {
            if (texturedSceneDraws > D3D12_MAX_SHADER_VISIBLE_DESCRIPTOR_HEAP_SIZE_TIER_1 / 2)
            {
                throw std::length_error("Too many textured scene draws for the Direct3D 12 descriptor heap.");
            }
            const D3D12_DESCRIPTOR_HEAP_DESC heap
            {
                .Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,
                .NumDescriptors = static_cast<UINT>(texturedSceneDraws) * 2,
                .Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,
            };
            ComPtr<ID3D12DescriptorHeap> descriptors;
            Check(Device->Device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&descriptors)), "Create textured scene descriptor table");
            Active->TexturedSceneSrv = std::move(descriptors);
            Active->TexturedSceneSrvCapacity = heap.NumDescriptors;
        }
        if (scene.UsesGBuffer)
        {
            PrepareDescriptors();
            if (!scene.RayInstances.empty())
            {
                const auto& transparency = scene.LightingEffects[LightingEffectIndex(RhiLightingEffect::Transparency)];
                const auto& reflections = scene.LightingEffects[LightingEffectIndex(RhiLightingEffect::Reflection)];
                const auto* atlas = !reflections.empty() && reflections.front().Texture ? reflections.front().Texture.get() :
                    transparency.empty() ? nullptr : transparency.front().Texture.get();
                const auto* snapshot = transparency.empty() ?
                    (opaqueScenePasses.empty() ? nullptr : opaqueScenePasses.back().Target.get()) :
                    transparency.front().RayTransparency->SceneColor.get();
                auto* native = Device->Device.Get();
                native->CreateShaderResourceView(atlas ? atlas->m_state->Texture.Get() : GBuffer.Get(), nullptr,
                    GetFrameDescriptor(d3d12::kRayBaseColorSrv));
                native->CreateShaderResourceView(snapshot ? snapshot->m_state->Texture.Get() : GBuffer.Get(), nullptr,
                    GetFrameDescriptor(d3d12::kRaySceneColorSrv));
            }
            for (std::size_t effect = 0; effect < kLightingEffectCount; ++effect)
            {
                const auto& draws = scene.LightingEffects[effect];
                if (effect < LightingEffectIndex(RhiLightingEffect::Transparency) || !draws.empty())
                {
                    PrepareEffectTarget(effect, !draws.empty() && draws.front().Pipeline->m_dispatchesRays);
                }
            }
        }
        if (!scene.DepthMap.Commands.empty())
        {
            if (!DepthMap)
            {
                CreateDepthMap();
            }
            BindDepthMap();
        }

        Check(Active->Allocator->Reset(), "Reset command allocator");
        Check(Active->Commands->Reset(Active->Allocator.Get(), nullptr), "Reset command list");
        auto& rayTemporary = Active->Temporary;
        std::unordered_map<RhiPipeline::State*, ComPtr<ID3D12Resource>> pendingMeshes;
        timer.Start(Active->Commands.Get(), RhiGpuPass::Total);
        RecordDeformations(scene, rayTemporary);
        timer.SetRayInstanceCount(static_cast<uint32_t>(scene.RayInstances.size()));
        auto rayScene = RecordRayScene(scene.RayInstances, scene.VertexUpdates, pendingMeshes, rayTemporary);

        if (scene.UsesGBuffer)
        {
            timer.Start(Active->Commands.Get(), RhiGpuPass::GBuffer);
            RecordGeometry(scene.GBuffer);
            timer.End(Active->Commands.Get(), RhiGpuPass::GBuffer);
        }
        for (const auto kind : RhiFramePasses::EffectOrder)
        {
            if (kind == RhiLightingEffect::Transparency && !opaqueScenePasses.empty())
            {
                timer.Start(Active->Commands.Get(), RhiGpuPass::SceneColor);
                for (const auto& pass : opaqueScenePasses)
                {
                    Active->Owners.push_back(pass.Target);
                    const auto& snapshot = *pass.Target->m_state;
                    auto barrier = Transition(snapshot.Texture.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                        D3D12_RESOURCE_STATE_RENDER_TARGET);
                    Active->Commands->ResourceBarrier(1, &barrier);
                    const auto output = snapshot.Rtv->GetCPUDescriptorHandleForHeapStart();
                    Active->Commands->ClearRenderTargetView(output, color.data(), 0, nullptr);
                    Active->Commands->OMSetRenderTargets(1, &output, FALSE, nullptr);
                    for (const auto& draw : pass.Commands)
                    {
                        EncodeDraw(draw, rayScene.get());
                    }
                    std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
                    Active->Commands->ResourceBarrier(1, &barrier);
                }
            }
            const auto& effect = scene.LightingEffects[LightingEffectIndex(kind)];
            if (effect.empty())
            {
                continue;
            }
            const auto pass = kLightingGpuPasses[LightingEffectIndex(effect.front().Pipeline->m_lightingEffect)];
            timer.Start(Active->Commands.Get(), pass);
            if (pass == RhiGpuPass::Shadow && !scene.DepthMap.Commands.empty())
            {
                RecordDepthMap(scene.DepthMap);
            }
            if (effect.front().Pipeline->m_dispatchesRays)
            {
                RecordRayDispatch(effect, *rayScene);
            }
            else
            {
                RecordLightingEffect(effect, rayScene.get());
            }
            timer.End(Active->Commands.Get(), pass);
        }

        if (opaqueScenePasses.empty())
        {
            timer.Start(Active->Commands.Get(), RhiGpuPass::SceneColor);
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
        Active->Commands->ResourceBarrier(1, &barrier);
        auto target = RtvHeap->GetCPUDescriptorHandleForHeapStart();
        target.ptr += static_cast<SIZE_T>(index) * RtvStride;
        Active->Commands->ClearRenderTargetView(target, color.data(), 0, nullptr);
        if (scene.SceneColorTarget)
        {
            Active->Owners.push_back(scene.SceneColorTarget);
            auto sceneBarrier = barrier;
            sceneBarrier.Transition.pResource = scene.SceneColorTarget->m_state->Texture.Get();
            sceneBarrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            Active->Commands->ResourceBarrier(1, &sceneBarrier);
            target = scene.SceneColorTarget->m_state->Rtv->GetCPUDescriptorHandleForHeapStart();
            Active->Commands->ClearRenderTargetView(target, color.data(), 0, nullptr);
        }
        const auto depth = DsvHeap->GetCPUDescriptorHandleForHeapStart();
        Active->Commands->ClearDepthStencilView(depth, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
        for (const auto& draw : commands)
        {
            Active->Commands->OMSetRenderTargets(1, &target, FALSE, draw.Pipeline->m_state->DepthTest ? &depth : nullptr);
            EncodeDraw(draw, rayScene.get());
        }

        timer.End(Active->Commands.Get(), RhiGpuPass::SceneColor);
        if (scene.SceneColorTarget)
        {
            auto transition = barrier;
            transition.Transition.pResource = scene.SceneColorTarget->m_state->Texture.Get();
            transition.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
            transition.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            Active->Commands->ResourceBarrier(1, &transition);
            for (std::size_t passIndex = 0; passIndex < scene.PostProcess.size(); ++passIndex)
            {
                const auto& pass = scene.PostProcess[passIndex];
                if (scene.StartsPostProcessTiming(passIndex))
                {
                    timer.Start(Active->Commands.Get(), *pass.Timing);
                }
                auto output = RtvHeap->GetCPUDescriptorHandleForHeapStart();
                output.ptr += static_cast<SIZE_T>(index) * RtvStride;
                if (pass.Target)
                {
                    Active->Owners.push_back(pass.Target);
                    transition.Transition.pResource = pass.Target->m_state->Texture.Get();
                    transition.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                    transition.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
                    Active->Commands->ResourceBarrier(1, &transition);
                    output = pass.Target->m_state->Rtv->GetCPUDescriptorHandleForHeapStart();
                    constexpr float transparent[4] = {};
                    Active->Commands->ClearRenderTargetView(output, transparent, 0, nullptr);
                }
                Active->Commands->OMSetRenderTargets(1, &output, FALSE, nullptr);
                for (const auto& draw : pass.Commands)
                {
                    EncodeDraw(draw);
                }
                if (pass.Target)
                {
                    std::swap(transition.Transition.StateBefore, transition.Transition.StateAfter);
                    Active->Commands->ResourceBarrier(1, &transition);
                }
                if (scene.EndsPostProcessTiming(passIndex))
                {
                    timer.End(Active->Commands.Get(), *pass.Timing);
                }
            }
            target = RtvHeap->GetCPUDescriptorHandleForHeapStart();
            target.ptr += static_cast<SIZE_T>(index) * RtvStride;
        }
        if (!scene.Overlay.empty() || !scene.TexturePasses.empty())
        {
            timer.Start(Active->Commands.Get(), RhiGpuPass::Overlay);
        }
        for (const auto& pass : scene.TexturePasses)
        {
            Active->Owners.push_back(pass.Target);
            auto& texture = *pass.Target->m_state;
            D3D12_RESOURCE_BARRIER textureBarrier
            {
                .Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION,
                .Transition =
                {
                    .pResource = texture.Texture.Get(),
                    .Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    .StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                    .StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET,
                },
            };
            Active->Commands->ResourceBarrier(1, &textureBarrier);
            const auto view = texture.Rtv->GetCPUDescriptorHandleForHeapStart();
            constexpr float clear[4]
            {
                0, 0, 0, 0,
            };
            Active->Commands->ClearRenderTargetView(view, clear, 0, nullptr);
            Active->Commands->OMSetRenderTargets(1, &view, FALSE, nullptr);
            for (const auto& draw : pass.Commands)
            {
                EncodeDraw(draw);
            }
            std::swap(textureBarrier.Transition.StateBefore, textureBarrier.Transition.StateAfter);
            Active->Commands->ResourceBarrier(1, &textureBarrier);
        }
        // Preserve the resolved scene and composite display overlays in recording order.
        Active->Commands->OMSetRenderTargets(1, &target, FALSE, nullptr);
        for (const auto& draw : scene.Overlay)
        {
            EncodeDraw(draw);
        }

        if (!scene.Overlay.empty() || !scene.TexturePasses.empty())
        {
            timer.End(Active->Commands.Get(), RhiGpuPass::Overlay);
        }
        std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
        Active->Commands->ResourceBarrier(1, &barrier);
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
            Active->Commands->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
        }

        timer.End(Active->Commands.Get(), RhiGpuPass::Total);
        timer.Resolve(Active->Commands.Get());
        Check(Active->Commands->Close(), "Close frame command list");
        ID3D12CommandList* commandLists[]
        {
            Active->Commands.Get(),
        };
        Active->Rays = rayScene;
        timer.EndCpu(RhiCpuPass::Encode, encodeStart);
        RetireCompleted();
        if (FenceValue - Retired >= kSubmissionLimit)
        {
            sample.WaitFence = FenceValue - kSubmissionLimit + 1;
            sample.WaitReason = RhiFenceWait::QueueLimit;
            const auto limitStart = timer.CpuNow();
            WaitUntil(sample.WaitFence);
            timer.EndCpu(RhiCpuPass::FenceWait, limitStart);
            RetireCompleted();
        }
        sample.QueueDepth = static_cast<uint32_t>(FenceValue - Retired + 1);
        const auto submitStart = timer.CpuNow();
        timer.Mark(&RhiFrameTimeline::SubmitStart);
        Device->GraphicsQueue->ExecuteCommandLists(1, commandLists);
        timer.Mark(&RhiFrameTimeline::SubmitEnd);
        timer.EndCpu(RhiCpuPass::Submit, submitStart);
        // Revisions describe ordered queue contents. Active owns every resource
        // consumed by this submission until Retired reaches its fence value.
        for (const auto& job : scene.VertexUpdates)
        {
            job.Geometry->m_uploadedRevision = job.Revision;
            auto& links = job.Geometry->m_state->DynamicLinks;
            if (!links.empty())
            {
                std::vector<uint32_t>().swap(links);
            }
        }
        for (const auto& job : scene.Skinning)
        {
            auto& skin = *job.Geometry->m_state;
            skin.SkinRevision = job.Revision;
            skin.SkinSourceUpload.Reset();
        }
        for (auto& [mesh, acceleration] : pendingMeshes)
        {
            mesh->RayGeometry = std::move(acceleration);
            mesh->RayGeometryDirty = false;
        }
        // Replacing the scene can drop the last references to evicted geometry.
        if (RayCache != rayScene)
        {
            const auto replaceStart = timer.CpuNow();
            RayCache = std::move(rayScene);
            if (timer.IsRecording())
            {
                sample.RayCacheReplaceMs = std::chrono::duration<double, std::milli>(
                    timer.CpuNow() - replaceStart).count();
            }
        }

        HRESULT result = S_OK;
        if (!offscreen)
        {
            // Windowed VSync-off requires matching creation, resize and present flags when supported.
            const UINT presentFlags = AllowsTearing ? DXGI_PRESENT_ALLOW_TEARING : 0u;
            const auto presentStart = timer.CpuNow();
            timer.Mark(&RhiFrameTimeline::PresentStart);
            result = Swapchain->Present(0, presentFlags);
            timer.EndCpu(RhiCpuPass::Present, presentStart);
            timer.Mark(&RhiFrameTimeline::PresentEnd);
        }

        SignalPending = true;
        ++FenceValue;
        Check(Device->GraphicsQueue->Signal(Fence.Get(), FenceValue), "Signal frame fence");
        SignalPending = false;

        Check(result, "Present");
        if (offscreen)
        {
            sample.WaitFence = FenceValue;
            sample.WaitReason = RhiFenceWait::Readback;
            const auto readStart = timer.CpuNow();
            WaitUntil(FenceValue);
            timer.EndCpu(RhiCpuPass::FenceWait, readStart);
        }
        RetireCompleted();
    }

    std::vector<uint8_t> D3d12FrameTarget::ReadPixels()
    {
        auto& timer = Active->GpuTimer;
        const auto start = timer.CpuNow();
        const auto rowSize = static_cast<size_t>(Width) * 4;
        std::vector<uint8_t> pixels(rowSize * Height);
        const D3D12_RANGE readRange
        {
            .Begin = static_cast<SIZE_T>(ReadbackLayout.Offset),
            .End = static_cast<SIZE_T>(ReadbackLayout.Offset + (Height - 1ull) * ReadbackLayout.Footprint.RowPitch + rowSize),
        };
        void* mapped = nullptr;
        Check(Readback->Map(0, &readRange, &mapped), "Map offscreen readback");
        const auto copyStart = timer.CpuNow();
        const auto* source = static_cast<const uint8_t*>(mapped) + ReadbackLayout.Offset;
        for (uint32_t y = 0; y < Height; ++y)
        {
            std::memcpy(pixels.data() + y * rowSize, source + static_cast<size_t>(y) * ReadbackLayout.Footprint.RowPitch,
                rowSize);
        }

        const auto copyEnd = timer.CpuNow();
        const D3D12_RANGE writtenRange
        {
            .Begin = 0,
            .End = 0,
        };
        Readback->Unmap(0, &writtenRange);
        if (timer.IsRecording())
        {
            timer.Sample().PixelReadback = RhiPixelReadback
            {
                .TotalMs = std::chrono::duration<double, std::milli>(timer.CpuNow() - start).count(),
                .CopyMs = std::chrono::duration<double, std::milli>(copyEnd - copyStart).count(),
                .Bytes = pixels.size(),
            };
            timer.Publish();
        }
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
        const RhiFramePasses& scene)
    {
        m_state->Submit(width, height, color, commands, scene);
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
            m_state->Submit(m_width, m_height, m_clearColor, m_framePasses.SceneColor, m_framePasses);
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
