#include "RhiFrame.h"
#include "RhiTexture.h"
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
        constexpr std::size_t kRowsPerInstance = 4;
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
            rows[first] = instance.BaseColorAndMetallic;
            for (std::size_t axis = 0; axis < instance.NormalToWorld.size(); ++axis)
            {
                rows[first + 1 + axis] = instance.NormalToWorld[axis];
            }
            rows[first + 1][3] = offset->second;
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

    uint32_t RhiFrame::AddDepthMapTransform(const RhiDepthMapTransform& transform)
    {
        check(m_recording);
        auto& transforms = m_scenePasses.DepthMap.SampleTransforms;
        const auto index = transforms.size();
        if (index == std::numeric_limits<uint32_t>::max())
        {
            throw std::length_error("Too many depth map transforms in this frame.");
        }
        transforms.push_back(transform);
        return static_cast<uint32_t>(index);
    }

    RhiViewport RhiFrame::GetDepthHierarchyViewport() const noexcept
    {
        return RhiDepthHierarchyPass::GetViewport(m_width, m_height);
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
        const bool depthOnly = draw.Pipeline->m_depthOnly;
        const auto& depthMap = m_scenePasses.DepthMap;
        if ((depthOnly && !depthMap.IsEnabled()) ||
            (draw.Pipeline->m_samplesDepthMap && draw.DepthMapTransformIndex >= depthMap.SampleTransforms.size()))
        {
            throw std::logic_error("Draw requires a registered depth map transform.");
        }
        if (draw.Pipeline->m_samplesGBuffer && m_scenePasses.Geometry.empty())
        {
            throw std::logic_error("Lighting requires recorded G-buffer geometry.");
        }
        if (draw.Pipeline->m_samplesRayScene && m_scenePasses.RayInstances.empty())
        {
            throw std::logic_error("Ray queries require recorded scene instances.");
        }
        if (draw.Pipeline->m_samplesRayVisibility && m_scenePasses.RayVisibility.empty())
        {
            throw std::logic_error("Lighting requires a recorded ray visibility pass.");
        }
        if (draw.Pipeline->m_samplesDepthHierarchy && m_scenePasses.DepthHierarchy.empty())
        {
            throw std::logic_error("Lighting requires a recorded depth hierarchy pass.");
        }
        if (draw.Pipeline->m_samplesSceneColor && m_scenePasses.SceneColor.empty())
        {
            throw std::logic_error("Lighting requires a recorded scene color pass.");
        }
        const auto hierarchy = GetDepthHierarchyViewport();
        const auto width = depthOnly ? RhiDepthMapPass::kResolution :
            (draw.Pipeline->m_writesDepthHierarchy ? hierarchy.Width : m_width);
        const auto height = depthOnly ? RhiDepthMapPass::kResolution :
            (draw.Pipeline->m_writesDepthHierarchy ? hierarchy.Height : m_height);
        const auto count = draw.Pipeline->m_vertexCount;
        if (draw.VertexCount == 0 || draw.VertexCount % 3 != 0 || draw.ConstantCount > draw.Constants.size() ||
            (count != 0 && (draw.FirstVertex > count || draw.VertexCount > count - draw.FirstVertex)) ||
            !draw.Viewport.Fits(width, height) ||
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
        auto& commands = depthOnly ? m_scenePasses.DepthMap.Commands :
            (draw.Pipeline->m_writesGBuffer ? m_scenePasses.Geometry :
                (draw.Pipeline->m_writesRayVisibility ? m_scenePasses.RayVisibility :
                    (draw.Pipeline->m_writesDepthHierarchy ? m_scenePasses.DepthHierarchy :
                        (draw.Pipeline->m_writesSceneColor ? m_scenePasses.SceneColor : m_commands))));
        commands.push_back(draw);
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
        m_scenePasses.RayInstances.push_back(instance);
    }

    void RhiFrame::CancelFrame() noexcept
    {
        m_commands.clear();
        m_scenePasses.DepthMap.Commands.clear();
        m_scenePasses.DepthMap.SampleTransforms.clear();
        m_scenePasses.Geometry.clear();
        m_scenePasses.RayVisibility.clear();
        m_scenePasses.DepthHierarchy.clear();
        m_scenePasses.SceneColor.clear();
        m_scenePasses.RayInstances.clear();
        m_recording = false;
    }
}
