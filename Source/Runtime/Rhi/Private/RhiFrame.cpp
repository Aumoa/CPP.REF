#include "RhiFrame.h"
#include "RhiTexture.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <unordered_map>

namespace libe
{
    std::vector<RhiRaySurfaceRow> BuildRaySurfaceTable(std::span<const RhiRayInstance> instances)
    {
        // HLSL uses exactly representable numeric offsets in the fourth matrix component.
        constexpr std::size_t kMaxRows = 1u << 24;
        constexpr std::size_t kRowsPerInstance = 6;
        if (instances.size() > kMaxRows / kRowsPerInstance)
        {
            throw std::length_error("Too many ray instances.");
        }

        std::vector<RhiRaySurfaceRow> rows(instances.size() * kRowsPerInstance);
        std::unordered_map<const std::vector<RhiRaySurfaceRow>*, float> offsets;
        for (std::size_t index = 0; index < instances.size(); ++index)
        {
            const auto& instance = instances[index];
            const auto& normals = *instance.VertexNormals;
            const auto [offset, inserted] = offsets.try_emplace(&normals, static_cast<float>(rows.size()));
            if (inserted)
            {
                if (normals.size() > kMaxRows - rows.size())
                {
                    throw std::length_error("Ray surface table exceeds its addressable size.");
                }
                rows.insert(rows.end(), normals.begin(), normals.end());
            }

            const auto first = index * kRowsPerInstance;
            rows[first] = instance.SurfaceInfo;
            for (std::size_t axis = 0; axis < instance.NormalToWorld.size(); ++axis)
            {
                rows[first + 1 + axis] = instance.NormalToWorld[axis];
            }
            rows[first + 1][3] = offset->second;
            rows[first + 4] = instance.SurfaceValues[0];
            rows[first + 5] = instance.SurfaceValues[1];
        }
        return rows;
    }

    void RhiFrame::BeginFrame(uint32_t width, uint32_t height, const std::array<float, 4>& clearColor)
    {
        if (!m_deviceIdentity || m_recording || width == 0 || height == 0)
        {
            throw std::logic_error("A fresh nonempty frame and initialized target are required.");
        }
        m_width = width;
        m_height = height;
        m_clearColor = clearColor;
        m_recording = true;
    }

    void RhiFrame::Draw(const RhiDrawCommand& draw)
    {
        check(m_recording);

        if (!draw.Pipeline || !draw.Pipeline->m_state ||
            draw.Pipeline->m_deviceIdentity != m_deviceIdentity)
        {
            throw std::logic_error("Draw requires an initialized pipeline from this device.");
        }
        if (draw.Pipeline->m_samplesTexture != static_cast<bool>(draw.Texture))
        {
            throw std::logic_error("Texture binding does not match the pipeline contract.");
        }
        if (draw.Texture && (!draw.Texture->IsInitialized() || draw.Texture->m_deviceIdentity != m_deviceIdentity))
        {
            throw std::logic_error("Draw texture must belong to the same device.");
        }
        if (draw.Pipeline->m_samplesGBuffer && m_framePasses.GBuffer.empty())
        {
            throw std::logic_error("Lighting requires recorded G-buffer geometry.");
        }
        if (draw.Pipeline->m_samplesRayScene && m_framePasses.RayInstances.empty())
        {
            throw std::logic_error("Ray tracing requires recorded scene instances.");
        }
        if (draw.Pipeline->m_samplesRayVisibility || draw.Pipeline->m_samplesRayReflections)
        {
            const auto required = draw.Pipeline->m_samplesRayReflections ? kRayEffectCount : 2;
            for (std::size_t index = 0; index < required; ++index)
            {
                if (index == RayEffectIndex(RhiRayEffect::AmbientOcclusion) && !draw.UsesAmbientOcclusion)
                {
                    continue;
                }
                if (m_framePasses.RayEffects[index].empty())
                {
                    throw std::logic_error("Lighting requires all recorded ray effect passes.");
                }
            }
        }
        const auto count = draw.Pipeline->m_vertexCount;
        if (draw.VertexCount == 0 || draw.VertexCount % 3 != 0 || draw.ConstantCount > draw.Constants.size() ||
            (draw.Pipeline->m_dispatchesRays && draw.ConstantCount != draw.Constants.size()) ||
            (count != 0 && (draw.FirstVertex > count || draw.VertexCount > count - draw.FirstVertex)) ||
            !draw.Viewport.Fits(m_width, m_height) ||
            draw.Viewport.X + draw.Viewport.Width > static_cast<uint32_t>(std::numeric_limits<int32_t>::max()) ||
            draw.Viewport.Y + draw.Viewport.Height > static_cast<uint32_t>(std::numeric_limits<int32_t>::max()))
        {
            throw std::invalid_argument("Invalid triangle draw or viewport.");
        }
        for (uint32_t i = 0; i < draw.ConstantCount; ++i)
        {
            if (!std::isfinite(draw.Constants[i]))
            {
                throw std::invalid_argument("Draw constants must be finite.");
            }
        }
        const auto effect = draw.Pipeline->m_rayEffect;
        check(draw.ColorPass != RhiColorPass::Slate ||
            (!draw.Pipeline->m_writesGBuffer && !draw.Pipeline->m_samplesGBuffer && effect == RhiRayEffect::None));
        auto& commands = draw.Pipeline->m_writesGBuffer ? m_framePasses.GBuffer :
            (effect != RhiRayEffect::None ? m_framePasses.RayEffects[RayEffectIndex(effect)] :
                (draw.ColorPass == RhiColorPass::Slate ? m_framePasses.Slate : m_framePasses.SceneColor));
        // A target uses one tracing path for all effects and views.
        check(effect == RhiRayEffect::None || std::ranges::all_of(m_framePasses.RayEffects, [&](const auto& pass)
        {
            return pass.empty() || pass.front().Pipeline->m_dispatchesRays == draw.Pipeline->m_dispatchesRays;
        }));
        commands.push_back(draw);
    }

    void RhiFrame::SetGpuProfiler(const std::shared_ptr<RhiGpuProfiler>& profiler)
    {
        check(m_recording);
        m_framePasses.Profiler = profiler;
    }

    void RhiFrame::EndRecording()
    {
        if (!m_recording)
        {
            throw std::logic_error("Submission requires an active frame.");
        }

        m_recording = false;
    }

    void RhiFrame::AddRayInstance(const RhiRayInstance& instance)
    {
        check(m_recording);
        if (!instance.Geometry || instance.Geometry->m_deviceIdentity != m_deviceIdentity ||
            !instance.Geometry->m_writesGBuffer || instance.Geometry->m_vertexCount == 0 ||
            !instance.VertexNormals || instance.VertexNormals->size() != instance.Geometry->m_vertexCount)
        {
            throw std::logic_error("Ray queries require a mesh pipeline from this device.");
        }
        m_framePasses.RayInstances.push_back(instance);
    }

    void RhiFrame::CancelFrame() noexcept
    {
        m_framePasses.SceneColor.clear();
        m_framePasses.GBuffer.clear();
        m_framePasses.Slate.clear();
        m_framePasses.Profiler.reset();
        for (auto& effect : m_framePasses.RayEffects)
        {
            effect.clear();
        }
        m_framePasses.RayInstances.clear();
        m_recording = false;
    }
}
