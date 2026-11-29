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
        const auto& geometry = desc.GeometrySource;
        if (geometry && (!desc.Vertices.empty() || geometry->m_deviceIdentity != device.m_state.get() ||
            geometry->m_vertexCount == 0 || (desc.WritesGBuffer && !geometry->m_writesGBuffer)))
        {
            throw std::invalid_argument("Invalid source for shared pipeline geometry.");
        }
        const bool hasVertices = geometry || !desc.Vertices.empty();
        if (desc.Vertices.size_bytes() > std::numeric_limits<uint32_t>::max() ||
            desc.VertexShader.empty() || desc.PixelShader.empty() != desc.DepthOnly ||
            (desc.DepthOnly && (!desc.DepthTest || desc.AlphaBlend || desc.SamplesTexture || desc.SamplesDepthMap)) ||
            (desc.SamplesTexture && (desc.SamplesDepthMap || desc.SamplesGBuffer)) ||
            (desc.WritesRayVisibility && (!desc.SamplesRayScene || desc.AlphaBlend)) ||
            (desc.SamplesRayVisibility && (!desc.SamplesGBuffer || desc.SamplesDepthMap || desc.WritesRayVisibility)) ||
            (desc.WritesGBuffer && (!desc.DepthTest || desc.DepthOnly || desc.AlphaBlend ||
                desc.SamplesTexture || desc.SamplesDepthMap || desc.SamplesGBuffer)) ||
            (desc.SamplesGBuffer && (desc.DepthOnly || desc.DepthTest || hasVertices)) ||
            (desc.WritesDepthHierarchy && (!desc.SamplesGBuffer || desc.AlphaBlend ||
                desc.SamplesDepthHierarchy || desc.SamplesDepthMap || desc.SamplesRayScene || desc.SamplesRayVisibility)) ||
            (desc.SamplesDepthHierarchy && (!desc.SamplesGBuffer || desc.SamplesRayScene)) ||
            (desc.WritesSceneColor && (!desc.SamplesGBuffer || !desc.SamplesDepthMap || desc.AlphaBlend ||
                desc.SamplesSceneColor || desc.WritesDepthHierarchy)) ||
            (desc.SamplesSceneColor && (!desc.SamplesGBuffer || desc.SamplesDepthMap || desc.SamplesRayScene ||
                desc.SamplesRayVisibility || desc.WritesDepthHierarchy)) ||
            (desc.SamplesRayScene && (!desc.SamplesGBuffer || desc.SamplesDepthMap || !device.GetInfo().SupportsRayQuery)) ||
            desc.VertexEntryPoint.empty() || (!desc.DepthOnly && desc.PixelEntryPoint.empty()) ||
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
        m_depthOnly = desc.DepthOnly;
        m_samplesDepthMap = desc.SamplesDepthMap;
        m_writesGBuffer = desc.WritesGBuffer;
        m_samplesGBuffer = desc.SamplesGBuffer;
        m_samplesRayScene = desc.SamplesRayScene;
        m_writesRayVisibility = desc.WritesRayVisibility;
        m_samplesRayVisibility = desc.SamplesRayVisibility;
        m_writesDepthHierarchy = desc.WritesDepthHierarchy;
        m_samplesDepthHierarchy = desc.SamplesDepthHierarchy;
        m_writesSceneColor = desc.WritesSceneColor;
        m_samplesSceneColor = desc.SamplesSceneColor;
    }
}
