#include "RhiTextureState.h"

#include <limits>
#include <stdexcept>
#include <utility>

namespace libe
{
    RhiTexture::RhiTexture() noexcept = default;
    RhiTexture::~RhiTexture() noexcept = default;

    void RhiTexture::Initialize(RhiDevice& device, const RhiTextureDesc& desc)
    {
        if (m_state || !device.IsInitialized())
        {
            throw std::logic_error("A fresh texture and initialized device are required.");
        }
        if (desc.Format != RhiTextureFormat::Rgba8Unorm && desc.Format != RhiTextureFormat::Rgba8Srgb &&
            desc.Format != RhiTextureFormat::Rgba32Float && desc.Format != RhiTextureFormat::R16Float)
        {
            throw std::invalid_argument("Unsupported texture format.");
        }
        if (desc.RenderTarget && desc.Format == RhiTextureFormat::Rgba32Float)
        {
            throw std::invalid_argument("Unsupported texture color attachment.");
        }
        const uint32_t pixelBytes = desc.Format == RhiTextureFormat::R16Float ? 2 :
            (desc.Format == RhiTextureFormat::Rgba32Float ? 16 : 4);
        if (desc.Width == 0 || desc.Height == 0 ||
            static_cast<uint64_t>(desc.Width) * desc.Height > std::numeric_limits<size_t>::max() / pixelBytes ||
            (desc.Pixels.size() != static_cast<size_t>(desc.Width) * desc.Height * pixelBytes &&
                !(desc.RenderTarget && desc.Pixels.empty())))
        {
            throw std::invalid_argument("Invalid texture data.");
        }

        @autoreleasepool
        {
            auto state = std::make_unique<State>();
            state->Device = device.m_state;
            state->PixelBytes = pixelBytes;
            // This backend targets Apple silicon. Reject oversized inputs before native validation.
            constexpr uint32_t kMaxTextureDimension = 16384;
            if (desc.Width > kMaxTextureDimension || desc.Height > kMaxTextureDimension)
            {
                throw std::invalid_argument("Metal texture dimensions exceed the supported limit.");
            }

            const auto format = desc.Format == RhiTextureFormat::Rgba8Unorm ? MTLPixelFormatRGBA8Unorm
                : desc.Format == RhiTextureFormat::Rgba8Srgb ? (desc.RenderTarget ? MTLPixelFormatBGRA8Unorm_sRGB : MTLPixelFormatRGBA8Unorm_sRGB)
                    : (desc.Format == RhiTextureFormat::R16Float ? MTLPixelFormatR16Float : MTLPixelFormatRGBA32Float);
            MTLTextureDescriptor* texture = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
                width:desc.Width height:desc.Height mipmapped:NO];
            texture.storageMode = MTLStorageModeShared;
            texture.usage = MTLTextureUsageShaderRead | (desc.RenderTarget ? MTLTextureUsageRenderTarget : 0);
            state->Texture = [state->Device->Device newTextureWithDescriptor:texture];
            if (state->Texture == nil)
            {
                throw std::runtime_error("Cannot allocate Metal texture.");
            }

            // replaceRegion consumes caller memory synchronously before any later draw is submitted.
            if (!desc.Pixels.empty())
            {
                [state->Texture replaceRegion:MTLRegionMake2D(0, 0, desc.Width, desc.Height) mipmapLevel:0
                    withBytes:desc.Pixels.data() bytesPerRow:static_cast<NSUInteger>(desc.Width) * pixelBytes];
            }
            MTLSamplerDescriptor* sampler = [[[MTLSamplerDescriptor alloc] init] autorelease];
            sampler.minFilter = MTLSamplerMinMagFilterNearest;
            sampler.magFilter = MTLSamplerMinMagFilterNearest;
            sampler.mipFilter = MTLSamplerMipFilterNotMipmapped;
            sampler.sAddressMode = MTLSamplerAddressModeClampToEdge;
            sampler.tAddressMode = MTLSamplerAddressModeClampToEdge;
            sampler.rAddressMode = MTLSamplerAddressModeClampToEdge;
            state->Sampler = [state->Device->Device newSamplerStateWithDescriptor:sampler];
            if (state->Sampler == nil)
            {
                throw std::runtime_error("Cannot allocate Metal texture sampler.");
            }

            m_width = desc.Width;
            m_height = desc.Height;
            m_renderTarget = desc.RenderTarget;
            m_deviceIdentity = device.m_state.get();
            m_state = std::move(state);
        }
    }

    void RhiTexture::Update(const RhiTextureRegion& region)
    {
        if (!m_state || m_renderTarget)
        {
            throw std::logic_error("Texture update requires an initialized upload texture.");
        }
        if (region.Width == 0 || region.Height == 0 ||
            region.X >= m_state->Texture.width || region.Y >= m_state->Texture.height ||
            region.Width > m_state->Texture.width - region.X || region.Height > m_state->Texture.height - region.Y ||
            static_cast<uint64_t>(region.Width) * region.Height > std::numeric_limits<size_t>::max() / m_state->PixelBytes ||
            region.Pixels.size() != static_cast<size_t>(region.Width) * region.Height * m_state->PixelBytes)
        {
            throw std::invalid_argument("Invalid texture update region.");
        }

        [m_state->Texture replaceRegion:MTLRegionMake2D(region.X, region.Y, region.Width, region.Height) mipmapLevel:0
            withBytes:region.Pixels.data() bytesPerRow:static_cast<NSUInteger>(region.Width) * m_state->PixelBytes];
    }
}
