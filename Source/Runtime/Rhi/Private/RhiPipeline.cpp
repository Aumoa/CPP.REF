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
        check(desc.LightingEffect >= RhiLightingEffect::None && desc.LightingEffect <= RhiLightingEffect::ShadowRefinement);
        check(!desc.ColorSource || (*desc.ColorSource > RhiLightingEffect::None &&
            *desc.ColorSource <= RhiLightingEffect::Transparency));
        check(!desc.WritesHdrSceneColor || (!desc.WritesTexture && !desc.DepthTest && !desc.DepthOnly &&
            !desc.WritesGBuffer && desc.LightingEffect == RhiLightingEffect::None));
        if (desc.ColorSource && (desc.SamplesTexture || desc.Textures[0] ||
            desc.SamplesGBuffer || desc.WritesGBuffer || desc.WritesTexture || desc.DepthOnly ||
            desc.LightingEffect != RhiLightingEffect::None))
        {
            throw std::invalid_argument("Effect color sources require a scene color pipeline.");
        }
        bool missingTexture = false;
        for (const auto& texture : desc.Textures)
        {
            if (!texture)
            {
                missingTexture = true;
            }
            else if (missingTexture || !texture->IsInitialized() || texture->m_deviceIdentity != device.m_state.get() ||
                desc.SamplesTexture || desc.SamplesRayScene)
            {
                throw std::invalid_argument("Invalid immutable pipeline texture bindings.");
            }
        }
        if (desc.SamplesGBuffer && desc.Textures[0] && (desc.WritesTexture || desc.Textures[1] || desc.SamplesDepthMap ||
            desc.SamplesVisibility || desc.LightingEffect != RhiLightingEffect::None))
        {
            throw std::invalid_argument("G-buffer sampling supports one immutable texture in a scene color pipeline.");
        }
        const auto& geometry = desc.GeometrySource;
        if (geometry && (!desc.Vertices.empty() || geometry->m_deviceIdentity != device.m_state.get() ||
            geometry->m_vertexCount == 0 || (desc.WritesGBuffer && !geometry->m_writesGBuffer)))
        {
            throw std::invalid_argument("Invalid source for shared pipeline geometry.");
        }
        if (desc.WritesTexture && (desc.DepthTest || desc.DepthOnly || desc.WritesGBuffer ||
            desc.SamplesDepthMap || desc.SamplesRayScene || desc.SamplesVisibility ||
            desc.LightingEffect != RhiLightingEffect::None || !desc.RayTracingLibrary.empty()))
        {
            throw std::invalid_argument("Texture passes require a color-only graphics pipeline.");
        }
        const auto& skin = desc.Skinning;
        const bool hasSkinning = !skin.Vertices.empty();
        if ((!desc.DynamicShader.empty() || !desc.DynamicCornerIds.empty()) &&
            (!desc.DynamicVertexCount || desc.DynamicShader.empty() ||
                desc.DynamicCornerIds.size() != desc.DynamicVertexCount ||
                desc.DynamicVertexCount > std::numeric_limits<uint32_t>::max() / 56u))
        {
            throw std::invalid_argument("Invalid dynamic mesh compute input.");
        }
        if (desc.DynamicVertexCount && (!device.GetInfo().SupportsDynamicMeshUpdates ||
            geometry || !desc.Vertices.empty() || hasSkinning || !desc.WritesGBuffer ||
            desc.DynamicVertexCount % 3 != 0 ||
            desc.DynamicVertexCount > std::numeric_limits<uint32_t>::max() / sizeof(RhiVertex)))
        {
            throw std::invalid_argument("Invalid dynamic vertex input.");
        }
        const bool hasVertices = geometry || !desc.Vertices.empty() || hasSkinning || desc.DynamicVertexCount;
        if (hasSkinning && (geometry || !desc.Vertices.empty() || !desc.WritesGBuffer ||
            skin.Shader.empty() || skin.PaletteBytes == 0 || skin.PaletteBytes % 64 != 0 ||
            skin.Vertices.size() > (1u << 24) / 3u))
        {
            throw std::invalid_argument("Invalid skinned vertex input.");
        }
        const bool dispatchesRays = !desc.RayTracingLibrary.empty();
        const bool samplesRayColor = desc.SamplesRayScene && (desc.LightingEffect == RhiLightingEffect::Reflection ||
            desc.LightingEffect == RhiLightingEffect::Transparency);
        const bool samplesSceneColor = desc.WritesHdrSceneColor && !desc.SamplesVisibility && !desc.SamplesDepthMap;
        if (desc.WritesHdrSceneColor && desc.SamplesRayScene &&
            (!device.GetInfo().SupportsRaySurfaceConstants || !desc.SamplesTexture || !desc.AlphaBlend || !hasVertices))
        {
            throw std::invalid_argument("Ray query surface requires extended constants and textured alpha geometry.");
        }
        if (dispatchesRays)
        {
            if (!device.GetInfo().SupportsRayDispatch || !desc.SamplesGBuffer || !desc.SamplesRayScene ||
                desc.LightingEffect == RhiLightingEffect::None || desc.WritesGBuffer || desc.SamplesVisibility || desc.SamplesReflections ||
                hasVertices || !desc.VertexShader.empty() || !desc.PixelShader.empty() ||
                desc.AlphaBlend || (desc.SamplesTexture && !samplesRayColor) || desc.DepthTest ||
                desc.RayEntryPoint.empty() || desc.RayEntryPoint.find('\0') != std::string_view::npos)
            {
                throw std::invalid_argument("Invalid ray dispatch pipeline description.");
            }
            return;
        }

        if (desc.Vertices.size_bytes() > std::numeric_limits<uint32_t>::max() ||
            desc.VertexShader.empty() || (desc.PixelShader.empty() != desc.DepthOnly) ||
            (desc.DepthOnly && (!desc.DepthTest || desc.SamplesGBuffer || desc.SamplesDepthMap || desc.AlphaBlend)) ||
            (desc.SamplesDepthMap && (!desc.SamplesGBuffer || desc.SamplesRayScene)) ||
            (desc.SamplesTexture && desc.SamplesGBuffer && !samplesRayColor && !samplesSceneColor) ||
            (desc.LightingEffect != RhiLightingEffect::None && (!desc.SamplesGBuffer || desc.AlphaBlend)) ||
            (desc.SamplesVisibility && (!desc.SamplesGBuffer ||
                (desc.LightingEffect != RhiLightingEffect::None && desc.LightingEffect != RhiLightingEffect::ShadowRefinement))) ||
            (desc.SamplesShadowRefinement &&
                (!desc.SamplesVisibility || desc.SamplesDepthMap || desc.LightingEffect != RhiLightingEffect::None)) ||
            (desc.SamplesReflections &&
                (!desc.SamplesVisibility || desc.SamplesRayScene)) ||
            (desc.WritesGBuffer && (!desc.DepthTest || desc.AlphaBlend ||
                desc.SamplesTexture || desc.SamplesGBuffer)) ||
            (desc.SamplesGBuffer && desc.DepthTest) ||
            (desc.SamplesRayScene && (!desc.SamplesGBuffer || !device.GetInfo().SupportsRayQuery)) ||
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
        m_dynamic = desc.DynamicVertexCount != 0;
        m_vertexCount = m_dynamic ? desc.DynamicVertexCount : desc.GeometrySource ? desc.GeometrySource->m_vertexCount :
            static_cast<uint32_t>(desc.Skinning.Vertices.empty() ? desc.Vertices.size() : desc.Skinning.Vertices.size());
        m_textures = desc.Textures;
        m_samplesTexture = desc.SamplesTexture;
        m_writesTexture = desc.WritesTexture;
        m_depthOnly = desc.DepthOnly;
        m_samplesDepthMap = desc.SamplesDepthMap;
        m_writesGBuffer = desc.WritesGBuffer;
        m_samplesGBuffer = desc.SamplesGBuffer;
        m_samplesRayScene = desc.SamplesRayScene;
        m_usesSurfaceMaterials = desc.UsesSurfaceMaterials || desc.SamplesRayScene || !desc.RayTracingLibrary.empty();
        m_lightingEffect = desc.LightingEffect;
        m_samplesVisibility = desc.SamplesVisibility;
        m_samplesReflections = desc.SamplesReflections;
        m_writesHdrSceneColor = desc.WritesHdrSceneColor;
        m_colorSource = desc.ColorSource;
        m_dispatchesRays = !desc.RayTracingLibrary.empty();
        m_skinPaletteBytes = desc.Skinning.PaletteBytes;
    }
}
