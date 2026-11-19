#include "RhiTextureState.h"
#include "RhiDeviceState.h"
#include <cstring>
#include <format>
#include <limits>
#include <stdexcept>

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

    RhiTexture::RhiTexture() noexcept = default;
    RhiTexture::~RhiTexture() noexcept = default;

    bool RhiTexture::IsInitialized() const noexcept
    {
        return m_state != nullptr;
    }

    void RhiTexture::Initialize(RhiDevice& device, const RhiTextureDesc& desc)
    {
        if (m_state || !device.IsInitialized())
        {
            throw std::logic_error("A fresh texture and initialized device are required.");
        }
        if (desc.Width == 0 || desc.Height == 0 ||
            static_cast<uint64_t>(desc.Width) * desc.Height > std::numeric_limits<size_t>::max() / 4 ||
            desc.Pixels.size() != static_cast<size_t>(desc.Width) * desc.Height * 4)
        {
            throw std::invalid_argument("Invalid RGBA8 texture data.");
        }

        auto result = std::make_unique<State>();
        result->Device = device.m_state;
        auto* native = result->Device->Device.Get();
        const D3D12_HEAP_PROPERTIES defaultHeap
        {
            .Type = D3D12_HEAP_TYPE_DEFAULT,
        };
        const D3D12_RESOURCE_DESC textureDesc
        {
            .Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D,
            .Width = desc.Width,
            .Height = desc.Height,
            .DepthOrArraySize = 1,
            .MipLevels = 1,
            .Format = DXGI_FORMAT_R8G8B8A8_UNORM,
            .SampleDesc =
            {
                .Count = 1,
            },
            .Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN,
        };
        Check(native->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &textureDesc,
            D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&result->Texture)), "Create texture");

        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
        UINT rows = 0;
        UINT64 rowSize = 0;
        UINT64 uploadSize = 0;
        native->GetCopyableFootprints(&textureDesc, 0, 1, 0, &footprint, &rows, &rowSize, &uploadSize);
        const D3D12_HEAP_PROPERTIES uploadHeap
        {
            .Type = D3D12_HEAP_TYPE_UPLOAD,
        };
        const D3D12_RESOURCE_DESC uploadDesc
        {
            .Dimension = D3D12_RESOURCE_DIMENSION_BUFFER,
            .Width = uploadSize,
            .Height = 1,
            .DepthOrArraySize = 1,
            .MipLevels = 1,
            .SampleDesc =
            {
                .Count = 1,
            },
            .Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR,
        };
        ComPtr<ID3D12Resource> upload;
        Check(native->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &uploadDesc,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&upload)), "Create texture upload buffer");
        void* mapped = nullptr;
        const D3D12_RANGE readRange
        {
            0, 0,
        };
        Check(upload->Map(0, &readRange, &mapped), "Map texture upload buffer");
        for (UINT row = 0; row < rows; ++row)
        {
            std::memcpy(static_cast<std::byte*>(mapped) + footprint.Offset + row * footprint.Footprint.RowPitch,
                desc.Pixels.data() + row * rowSize, static_cast<size_t>(rowSize));
        }
        upload->Unmap(0, nullptr);

        ComPtr<ID3D12CommandAllocator> allocator;
        ComPtr<ID3D12GraphicsCommandList> commands;
        Check(native->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)),
            "Create texture command allocator");
        Check(native->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr,
            IID_PPV_ARGS(&commands)), "Create texture command list");
        const D3D12_TEXTURE_COPY_LOCATION destination
        {
            .pResource = result->Texture.Get(),
            .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX,
            .SubresourceIndex = 0,
        };
        const D3D12_TEXTURE_COPY_LOCATION source
        {
            .pResource = upload.Get(),
            .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT,
            .PlacedFootprint = footprint,
        };
        commands->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
        const D3D12_RESOURCE_BARRIER barrier
        {
            .Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION,
            .Transition =
            {
                .pResource = result->Texture.Get(),
                .Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                .StateBefore = D3D12_RESOURCE_STATE_COPY_DEST,
                .StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
            },
        };
        commands->ResourceBarrier(1, &barrier);
        Check(commands->Close(), "Close texture command list");
        ComPtr<ID3D12Fence> fence;
        Check(native->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "Create texture upload fence");
        ID3D12CommandList* lists[]
        {
            commands.Get(),
        };
        result->Device->GraphicsQueue->ExecuteCommandLists(1, lists);
        Check(result->Device->GraphicsQueue->Signal(fence.Get(), 1), "Signal texture upload fence");
        for (;;)
        {
            const auto completed = fence->GetCompletedValue();
            if (completed == UINT64_MAX)
            {
                throw std::runtime_error("Device lost during texture upload.");
            }
            if (completed >= 1)
            {
                break;
            }
            Sleep(1);
        }
        const D3D12_DESCRIPTOR_HEAP_DESC heapDesc
        {
            .Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,
            .NumDescriptors = 1,
            .Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,
        };
        Check(native->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&result->Heap)), "Create texture descriptor heap");
        const D3D12_SHADER_RESOURCE_VIEW_DESC view
        {
            .Format = DXGI_FORMAT_R8G8B8A8_UNORM,
            .ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D,
            .Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING,
            .Texture2D =
            {
                .MipLevels = 1,
            },
        };
        native->CreateShaderResourceView(result->Texture.Get(), &view, result->Heap->GetCPUDescriptorHandleForHeapStart());
        m_deviceIdentity = device.m_state.get();
        m_state = std::move(result);
    }
}
