#include "RhiTextureState.h"
#include "RhiPreparationTimer.h"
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

    void RhiTexture::Initialize(RhiDevice& device, const RhiTextureDesc& desc)
    {
        if (m_state || !device.IsInitialized())
        {
            throw std::logic_error("A fresh texture and initialized device are required.");
        }
        const uint32_t pixelBytes = TexturePixelBytes(desc.Format);
        if (pixelBytes == 0)
        {
            throw std::invalid_argument("Unsupported texture format.");
        }
        if (desc.RenderTarget && desc.Format == RhiTextureFormat::Rgba32Float)
        {
            throw std::invalid_argument("Unsupported texture color attachment.");
        }
        if (desc.Width == 0 || desc.Height == 0 ||
            static_cast<uint64_t>(desc.Width) * desc.Height > std::numeric_limits<size_t>::max() / pixelBytes ||
            (desc.Pixels.size() != static_cast<size_t>(desc.Width) * desc.Height * pixelBytes &&
                !(desc.RenderTarget && desc.Pixels.empty())))
        {
            throw std::invalid_argument("Invalid texture data.");
        }

        auto result = std::make_unique<State>();
        result->Device = device.m_state;
        auto* native = result->Device->Device.Get();
        const auto format = desc.Format == RhiTextureFormat::Rgba8Unorm
            ? DXGI_FORMAT_R8G8B8A8_UNORM
            : desc.Format == RhiTextureFormat::Rgba8Srgb ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB
                : desc.Format == RhiTextureFormat::R32Float ? DXGI_FORMAT_R32_FLOAT
                : desc.Format == RhiTextureFormat::R16Float ? DXGI_FORMAT_R16_FLOAT
                : desc.Format == RhiTextureFormat::Rgba16Float ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R32G32B32A32_FLOAT;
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
            .Format = format,
            .SampleDesc =
            {
                .Count = 1,
            },
            .Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN,
            .Flags = desc.RenderTarget ? D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET : D3D12_RESOURCE_FLAG_NONE,
        };
        const D3D12_CLEAR_VALUE clear
        {
            .Format = format,
            .Color =
            {
                desc.OptimizedClearColor[0], desc.OptimizedClearColor[1],
                desc.OptimizedClearColor[2], desc.OptimizedClearColor[3],
            },
        };
        Check(native->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &textureDesc,
            desc.Pixels.empty() ? D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE : D3D12_RESOURCE_STATE_COPY_DEST,
            desc.RenderTarget ? &clear : nullptr, IID_PPV_ARGS(&result->Texture)), "Create texture");

        result->PixelBytes = pixelBytes;
        result->Width = desc.Width;
        result->Height = desc.Height;
        if (!desc.Pixels.empty())
        {
            result->Upload(RhiTextureRegion
            {
                .Width = desc.Width,
                .Height = desc.Height,
                .Pixels = desc.Pixels,
            }, true);
        }
        if (desc.RenderTarget)
        {
            const D3D12_DESCRIPTOR_HEAP_DESC rtv
            {
                .Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV,
                .NumDescriptors = 1,
            };
            Check(native->CreateDescriptorHeap(&rtv, IID_PPV_ARGS(&result->Rtv)), "Create texture color view heap");
            native->CreateRenderTargetView(result->Texture.Get(), nullptr, result->Rtv->GetCPUDescriptorHandleForHeapStart());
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
            .Format = format,
            .ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D,
            .Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING,
            .Texture2D =
            {
                .MipLevels = 1,
            },
        };
        native->CreateShaderResourceView(result->Texture.Get(), &view, result->Heap->GetCPUDescriptorHandleForHeapStart());
        m_width = desc.Width;
        m_format = desc.Format;
        m_height = desc.Height;
        m_renderTarget = desc.RenderTarget;
        m_deviceIdentity = device.m_state.get();
        m_state = std::move(result);
    }

    void RhiTexture::State::Upload(const RhiTextureRegion& region, bool initial)
    {
        const detail::PreparationTimer uploadTimer(&RhiRenderPreparation::TextureUploadMs);
        if (auto* stats = detail::PreparationCapture::Current())
        {
            ++stats->TextureUploads;
            stats->TextureUploadBytes += region.Pixels.size_bytes();
        }
        auto* native = Device->Device.Get();
        auto textureDesc = Texture->GetDesc();
        textureDesc.Width = region.Width;
        textureDesc.Height = region.Height;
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
                region.Pixels.data() + row * rowSize, static_cast<size_t>(rowSize));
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
            .pResource = Texture.Get(),
            .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX,
            .SubresourceIndex = 0,
        };
        const D3D12_TEXTURE_COPY_LOCATION source
        {
            .pResource = upload.Get(),
            .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT,
            .PlacedFootprint = footprint,
        };
        if (!initial)
        {
            const D3D12_RESOURCE_BARRIER before
            {
                .Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION,
                .Transition =
                {
                    .pResource = Texture.Get(),
                    .Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    .StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                    .StateAfter = D3D12_RESOURCE_STATE_COPY_DEST,
                },
            };
            commands->ResourceBarrier(1, &before);
        }
        commands->CopyTextureRegion(&destination, region.X, region.Y, 0, &source, nullptr);
        const D3D12_RESOURCE_BARRIER barrier
        {
            .Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION,
            .Transition =
            {
                .pResource = Texture.Get(),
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
        Device->GraphicsQueue->ExecuteCommandLists(1, lists);
        Check(Device->GraphicsQueue->Signal(fence.Get(), 1), "Signal texture upload fence");
        const detail::PreparationTimer wait(&RhiRenderPreparation::UploadWaitMs);
        // A null event blocks until completion without rounding a small upload
        // up to the OS sleep interval. Keep staging resources alive even if
        // the kernel cannot allocate the wait registration.
        if (fence->GetCompletedValue() < 1 && FAILED(fence->SetEventOnCompletion(1, nullptr)))
        {
            while (fence->GetCompletedValue() < 1)
            {
                Sleep(1);
            }
        }
        if (fence->GetCompletedValue() == UINT64_MAX)
        {
            throw std::runtime_error("Device lost during texture upload.");
        }
    }

    void RhiTexture::Update(const RhiTextureRegion& region)
    {
        if (!m_state || m_renderTarget)
        {
            throw std::logic_error("Texture update requires an initialized upload texture.");
        }
        if (region.Width == 0 || region.Height == 0 ||
            region.X >= m_state->Width || region.Y >= m_state->Height ||
            region.Width > m_state->Width - region.X || region.Height > m_state->Height - region.Y ||
            static_cast<uint64_t>(region.Width) * region.Height > std::numeric_limits<size_t>::max() / m_state->PixelBytes ||
            region.Pixels.size() != static_cast<size_t>(region.Width) * region.Height * m_state->PixelBytes)
        {
            throw std::invalid_argument("Invalid texture update region.");
        }

        m_state->Upload(region, false);
    }

}
