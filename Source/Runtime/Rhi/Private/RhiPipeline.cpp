#include "RhiPipeline.h"
#include "RhiDevice.h"
#include <limits>
#include <stdexcept>

namespace libe
{
    void RhiPipeline::ValidateDescription(const RhiDevice& device, const RhiPipelineDesc& desc) const
    {
        if (m_state || !device.IsInitialized())
        {
            throw std::logic_error("A fresh pipeline and initialized device are required.");
        }
        check(desc.RayEffect >= RhiRayEffect::None && desc.RayEffect <= RhiRayEffect::Reflection);
        const auto& geometry = desc.GeometrySource;
        if (geometry && (!desc.Vertices.empty() || geometry->m_deviceIdentity != device.m_state.get() ||
            geometry->m_vertexCount == 0 || (desc.WritesGBuffer && !geometry->m_writesGBuffer)))
        {
            throw std::invalid_argument("Invalid source for shared pipeline geometry.");
        }
        const bool hasVertices = geometry || !desc.Vertices.empty();
        const bool dispatchesRays = !desc.RayTracingLibrary.empty();
        if (dispatchesRays)
        {
            if (!device.GetInfo().SupportsRayDispatch || !desc.SamplesGBuffer || !desc.SamplesRayScene ||
                desc.RayEffect == RhiRayEffect::None || desc.WritesGBuffer || desc.SamplesRayVisibility || desc.SamplesRayReflections ||
                hasVertices || !desc.VertexShader.empty() || !desc.PixelShader.empty() ||
                desc.AlphaBlend || desc.SamplesTexture || desc.DepthTest ||
                desc.RayEntryPoint.empty() || desc.RayEntryPoint.find('\0') != std::string_view::npos)
            {
                throw std::invalid_argument("Invalid ray dispatch pipeline description.");
            }
            return;
        }

        if (desc.Vertices.size_bytes() > std::numeric_limits<uint32_t>::max() ||
            desc.VertexShader.empty() || desc.PixelShader.empty() ||
            (desc.SamplesTexture && desc.SamplesGBuffer) ||
            (desc.RayEffect != RhiRayEffect::None && (!desc.SamplesRayScene || desc.AlphaBlend)) ||
            (desc.SamplesRayVisibility && (!desc.SamplesGBuffer || desc.RayEffect != RhiRayEffect::None)) ||
            (desc.SamplesRayReflections &&
                (!desc.SamplesRayVisibility || desc.SamplesRayScene)) ||
            (desc.WritesGBuffer && (!desc.DepthTest || desc.AlphaBlend ||
                desc.SamplesTexture || desc.SamplesGBuffer)) ||
            (desc.SamplesGBuffer && (desc.DepthTest || hasVertices)) ||
            (desc.SamplesRayScene && (!desc.SamplesGBuffer || !device.GetInfo().SupportsRayQuery)) ||
            desc.VertexEntryPoint.empty() || desc.PixelEntryPoint.empty() ||
            desc.VertexEntryPoint.find('\0') != std::string_view::npos ||
            desc.PixelEntryPoint.find('\0') != std::string_view::npos)
        {
            throw std::invalid_argument("Invalid graphics pipeline description.");
        }
    }

    void RhiPipeline::SetDrawContract(const RhiDevice& device, const RhiPipelineDesc& desc) noexcept
    {
        m_deviceIdentity = device.m_state.get();
        m_vertexCount = desc.GeometrySource ? desc.GeometrySource->m_vertexCount :
            static_cast<uint32_t>(desc.Vertices.size());
        m_samplesTexture = desc.SamplesTexture;
        m_writesGBuffer = desc.WritesGBuffer;
        m_samplesGBuffer = desc.SamplesGBuffer;
        m_samplesRayScene = desc.SamplesRayScene;
        m_rayEffect = desc.RayEffect;
        m_samplesRayVisibility = desc.SamplesRayVisibility;
        m_samplesRayReflections = desc.SamplesRayReflections;
        m_dispatchesRays = !desc.RayTracingLibrary.empty();
    }
}
