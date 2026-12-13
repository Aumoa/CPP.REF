#include "RhiFrame.h"
#include "BuildConfig.h"
#include "RhiTexture.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <unordered_map>

namespace libe
{
    RhiRaySurfaceTable BuildRaySurfaceTable(std::span<const RhiRayInstance> instances)
    {
        return BuildRaySurfaceUpdate(instances, {});
    }

    RhiRaySurfaceTable BuildRaySurfaceUpdate(std::span<const RhiRayInstance> instances,
        std::span<const RhiRayInstance> resident)
    {
        // HLSL uses exactly representable numeric offsets in the fourth matrix component.
        constexpr uint32_t kMaxRows = 1u << 24;
        constexpr std::size_t kRowsPerInstance = 6;
        constexpr std::size_t kRowsPerOverlayLayer = 2;
        constexpr std::size_t kRowsPerDecal = 5;
        if (instances.size() > kMaxRows / kRowsPerInstance)
        {
            throw std::length_error("Too many ray instances.");
        }

        // Keep the headers and overlay records contiguous so a pose, material or
        // transform change never requires re-uploading the immutable mesh arrays.
        const auto headerRows = instances.size() * kRowsPerInstance;
        auto prefixRows = headerRows;
        for (const auto& instance : instances)
        {
            if (instance.OverlayLayers.size() > (kMaxRows - prefixRows) / kRowsPerOverlayLayer)
            {
                throw std::length_error("Ray surface table exceeds its addressable size.");
            }
            prefixRows += instance.OverlayLayers.size() * kRowsPerOverlayLayer;
        }

        auto decalRow = prefixRows;
        const auto countDecals = [](std::span<const RhiRayInstance> source)
        {
            return std::accumulate(source.begin(), source.end(), std::size_t(0),
                [](std::size_t count, const RhiRayInstance& instance)
                {
                    return count + instance.ProjectedDecals.size();
                });
        };
        const auto decalCount = countDecals(instances);
        if (decalCount > (kMaxRows - prefixRows) / kRowsPerDecal)
        {
            throw std::length_error("Ray surface table exceeds its addressable size.");
        }
        prefixRows += decalCount * kRowsPerDecal;

        const bool reuse = !resident.empty() && std::ranges::equal(instances, resident,
            [](const RhiRayInstance& a, const RhiRayInstance& b)
            {
                return a.Geometry == b.Geometry && a.SkinVertexCount == b.SkinVertexCount &&
                    a.VertexNormals == b.VertexNormals && a.VertexUvs == b.VertexUvs &&
                    a.OverlayLayers.size() == b.OverlayLayers.size();
            }) && decalCount == countDecals(resident);
        RhiRaySurfaceTable table
        {
            .Rows = std::vector<RhiRaySurfaceRow>(prefixRows),
            .SkinNormals = {},
            .RowCount = static_cast<uint32_t>(prefixRows),
            .ReusesStaticRows = reuse,
        };
        std::unordered_map<const std::vector<RhiRaySurfaceRow>*, uint32_t> staticOffsets;
        const auto addRows = [&](const std::shared_ptr<const std::vector<RhiRaySurfaceRow>>& rows)
        {
            if (!rows)
            {
                return;
            }

            if (staticOffsets.try_emplace(rows.get(), table.RowCount).second)
            {
                if (rows->size() > kMaxRows - table.RowCount)
                {
                    throw std::length_error("Ray surface table exceeds its addressable size.");
                }
                table.RowCount += static_cast<uint32_t>(rows->size());
                if (!reuse)
                {
                    table.Rows.insert(table.Rows.end(), rows->begin(), rows->end());
                }
            }
        };
        const auto textureRow = [](const std::array<uint32_t, 3>& texture, float extra)
        {
            return RhiRaySurfaceRow
            {
                std::bit_cast<float>(texture[0]), static_cast<float>(texture[1]),
                static_cast<float>(texture[2]), extra,
            };
        };
        auto overlayRow = headerRows;
        for (std::size_t index = 0; index < instances.size(); ++index)
        {
            const auto& instance = instances[index];
            addRows(instance.VertexNormals);
            addRows(instance.VertexUvs);

            const auto first = index * kRowsPerInstance;
            const float uvOffset = instance.VertexUvs ? static_cast<float>(staticOffsets.at(instance.VertexUvs.get())) : 0.0f;
            const auto& layers = instance.OverlayLayers;
            table.Rows[first] = instance.SurfaceInfo;
            if (!instance.ProjectedDecals.empty())
            {
                table.Rows[first + 4][2] = static_cast<float>(decalRow);
                table.Rows[first + 4][3] = static_cast<float>(instance.ProjectedDecals.size());
                for (const auto& decal : instance.ProjectedDecals)
                {
                    for (const auto& axis : decal.WorldToProjector)
                    {
                        table.Rows[decalRow++] = axis;
                    }
                    table.Rows[decalRow++] = decal.Tint;
                    table.Rows[decalRow++] = textureRow(decal.Texture, 0.0f);
                }
            }
            if (layers.empty())
            {
                table.Rows[first + 5] = textureRow(instance.BaseColorTexture, uvOffset);
                continue;
            }

            // A positive tag is the opaque hair caster's group; a negative tag encodes overlay layers.
            table.Rows[first][3] = -static_cast<float>(layers.size());
            table.Rows[first + 5] = RhiRaySurfaceRow
            {
                static_cast<float>(overlayRow), 0.0f, 0.0f, uvOffset,
            };
            for (const auto& layer : layers)
            {
                table.Rows[overlayRow++] = textureRow(layer.BaseColorTexture, static_cast<float>(layer.ShaderId));
                table.Rows[overlayRow++][0] = std::bit_cast<float>(layer.MaterialRow);
            }
        }

        std::unordered_map<const RhiPipeline*, uint32_t> skinOffsets;
        for (std::size_t index = 0; index < instances.size(); ++index)
        {
            const auto& instance = instances[index];
            uint32_t normalOffset;
            if (instance.VertexNormals)
            {
                normalOffset = staticOffsets.at(instance.VertexNormals.get());
            }
            else
            {
                const auto* geometry = instance.Geometry.get();
                const auto [offset, inserted] = skinOffsets.try_emplace(geometry, table.RowCount);
                normalOffset = offset->second;
                if (inserted)
                {
                    if (instance.SkinVertexCount > kMaxRows - table.RowCount)
                    {
                        throw std::length_error("Ray surface table exceeds its addressable size.");
                    }
                    table.SkinNormals.push_back(RhiRayNormalCopy
                    {
                        .Geometry = geometry,
                        .VertexCount = instance.SkinVertexCount,
                        .DestinationRow = table.RowCount,
                        .ResidentRevision = reuse ? resident[index].SkinRevision : 0,
                        .Revision = instance.SkinRevision,
                    });
                    table.RowCount += instance.SkinVertexCount;
                }
            }

            const auto first = index * kRowsPerInstance;
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                table.Rows[first + 1 + axis] = instance.NormalToWorld[axis];
            }
            table.Rows[first + 1][3] = static_cast<float>(normalOffset);
            table.Rows[first + 4][0] = std::bit_cast<float>(instance.MaterialRow);
            table.Rows[first + 4][1] = static_cast<float>(instance.Mask);
        }
        return table;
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

    void RhiFrame::ValidateDraw(const RhiDrawCommand& draw, uint32_t width, uint32_t height, bool texturePass) const
    {
        check(m_recording);

        if (!draw.Pipeline || draw.Pipeline->m_writesTexture != texturePass || !draw.Pipeline->m_state ||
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
        if (draw.Pipeline->m_colorSource &&
            m_framePasses.LightingEffects[LightingEffectIndex(*draw.Pipeline->m_colorSource)].empty())
        {
            throw std::logic_error("Color sampling requires a recorded effect.");
        }
        if (draw.Pipeline->m_samplesRayScene && m_framePasses.RayInstances.empty())
        {
            throw std::logic_error("Ray tracing requires recorded scene instances.");
        }
        const bool rayTransparency = draw.Pipeline->m_samplesRayScene &&
            (draw.Pipeline->m_writesHdrSceneColor || draw.Pipeline->m_lightingEffect == RhiLightingEffect::Transparency);
        if (rayTransparency != static_cast<bool>(draw.RayTransparency) ||
            (rayTransparency && (!draw.Texture || !draw.RayTransparency->SceneColor ||
                draw.RayTransparency->SceneColor->m_deviceIdentity != m_deviceIdentity ||
                draw.ConstantCount != draw.Constants.size())))
        {
            throw std::logic_error("Ray transparency requires a material atlas, scene color and complete draw constants.");
        }
        if (draw.Pipeline->m_samplesDepthMap && m_framePasses.DepthMap.Commands.empty())
        {
            throw std::logic_error("Shadow sampling requires a recorded depth map.");
        }
        const auto extent = draw.Pipeline->m_depthOnly ? RhiDepthMapPass::kResolution : width;
        const auto extentHeight = draw.Pipeline->m_depthOnly ? RhiDepthMapPass::kResolution : height;
        const auto count = draw.Pipeline->m_vertexCount;
        if (draw.VertexCount == 0 || draw.VertexCount % 3 != 0 || draw.ConstantCount > draw.Constants.size() ||
            (draw.Pipeline->m_dispatchesRays && draw.ConstantCount != draw.Constants.size()) ||
            (count != 0 && (draw.FirstVertex > count || draw.VertexCount > count - draw.FirstVertex)) ||
            !draw.Viewport.Fits(extent, extentHeight) ||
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
    }

    void RhiFrame::Draw(const RhiDrawCommand& draw)
    {
        ValidateDraw(draw, m_width, m_height, false);
        const auto effect = draw.Pipeline->m_lightingEffect;
        m_framePasses.UsesGBuffer |= draw.Pipeline->m_samplesGBuffer || draw.Pipeline->m_writesGBuffer;
        check(draw.ColorPass != RhiColorPass::Overlay ||
            (!draw.Pipeline->m_depthOnly && !draw.Pipeline->m_writesGBuffer && !draw.Pipeline->m_writesHdrSceneColor &&
                !draw.Pipeline->m_samplesDepthMap && !draw.Pipeline->m_samplesRayScene &&
                !draw.Pipeline->m_samplesVisibility && !draw.Pipeline->m_colorSource &&
                effect == RhiLightingEffect::None));
        auto& commands = draw.Pipeline->m_depthOnly ? m_framePasses.DepthMap.Commands :
            (draw.Pipeline->m_writesGBuffer ? m_framePasses.GBuffer :
            (effect != RhiLightingEffect::None ? m_framePasses.LightingEffects[LightingEffectIndex(effect)] :
                (draw.ColorPass == RhiColorPass::Overlay ? m_framePasses.Overlay : m_framePasses.SceneColor)));
        check(effect == RhiLightingEffect::None || commands.empty() ||
            commands.front().Pipeline->m_dispatchesRays == draw.Pipeline->m_dispatchesRays);
        check((effect != RhiLightingEffect::Reflection && effect != RhiLightingEffect::Transparency) ||
            commands.empty() || commands.front().Texture == draw.Texture);
        commands.push_back(draw);
    }

    void RhiFrame::DrawToTexture(const std::shared_ptr<RhiTexture>& texture,
        std::span<const RhiDrawCommand> commands)
    {
        check(m_recording);
        if (!texture || !texture->m_renderTarget || texture->m_deviceIdentity != m_deviceIdentity)
        {
            throw std::invalid_argument("Texture pass requires a renderable texture from this device.");
        }
        for (const auto& draw : commands)
        {
            ValidateDraw(draw, texture->m_width, texture->m_height, true);
            check(draw.Texture != texture && !draw.Pipeline->m_samplesGBuffer);
        }
        m_framePasses.TexturePasses.push_back(RhiTexturePass
        {
            .Target = texture,
            .Commands = std::vector<RhiDrawCommand>(commands.begin(), commands.end()),
        });
    }

    void RhiFrame::FinishOpaqueScene(const std::shared_ptr<RhiTexture>& snapshot)
    {
        check(m_recording && snapshot && snapshot->m_renderTarget);
        check(snapshot->m_deviceIdentity == m_deviceIdentity && snapshot->m_format == RhiTextureFormat::Rgba16Float);
        check(snapshot->m_width == m_width && snapshot->m_height == m_height);
        check(m_framePasses.OpaqueScenePassCount < m_framePasses.OpaqueScenePasses.size());
        check(std::ranges::none_of(m_framePasses.GetOpaqueScenePasses(), [&](const auto& pass)
        {
            return pass.Target == snapshot;
        }));
        auto& pass = m_framePasses.OpaqueScenePasses[m_framePasses.OpaqueScenePassCount++];
        pass.Target = snapshot;
        pass.Commands.swap(m_framePasses.SceneColor);
    }

    void RhiFrame::SetPostProcess(const std::shared_ptr<RhiTexture>& sceneColor,
        std::span<const RhiTexturePass> passes)
    {
        check(m_recording && sceneColor && sceneColor->m_renderTarget && !passes.empty());
        check(sceneColor->m_deviceIdentity == m_deviceIdentity);
        check(sceneColor->m_width == m_width && sceneColor->m_height == m_height);
        for (const auto& pass : passes)
        {
            check(!pass.Target || (pass.Target->m_renderTarget && pass.Target->m_deviceIdentity == m_deviceIdentity));
            const auto width = pass.Target ? pass.Target->m_width : m_width;
            const auto height = pass.Target ? pass.Target->m_height : m_height;
            for (const auto& draw : pass.Commands)
            {
                ValidateDraw(draw, width, height, pass.Target != nullptr);
                m_framePasses.UsesGBuffer |= draw.Pipeline->m_samplesGBuffer;
#if DO_CHECK
                for (const auto& input : draw.Pipeline->m_textures)
                {
                    check(!input || input != pass.Target);
                }
#endif
            }
        }
        check(!passes.back().Target);
        m_framePasses.SceneColorTarget = sceneColor;
        m_framePasses.PostProcess.assign(passes.begin(), passes.end());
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
#if DO_CHECK
        const bool hdr = m_framePasses.SceneColorTarget &&
            m_framePasses.SceneColorTarget->m_format == RhiTextureFormat::Rgba16Float;
        for (const auto& pass : m_framePasses.GetOpaqueScenePasses())
        {
            check(hdr && pass.Target != m_framePasses.SceneColorTarget);
            for (const auto& draw : pass.Commands)
            {
                check(draw.Pipeline->m_writesHdrSceneColor && draw.Texture != pass.Target);
            }
        }
        for (const auto& draw : m_framePasses.SceneColor)
        {
            check(draw.Pipeline->m_writesHdrSceneColor == hdr);
        }
#endif

        m_recording = false;
    }

    void RhiFrame::AddRayInstance(const RhiRayInstance& instance)
    {
        check(m_recording);
        if (!instance.Geometry || instance.Geometry->m_deviceIdentity != m_deviceIdentity ||
            !instance.Geometry->m_writesGBuffer || instance.Geometry->m_vertexCount == 0 ||
            (instance.SkinRevision != 0
                ? (instance.VertexNormals ||
                    (!instance.Geometry->m_dynamic && instance.Geometry->m_skinPaletteBytes == 0) ||
                    instance.SkinVertexCount != instance.Geometry->m_vertexCount)
                : (!instance.VertexNormals || instance.VertexNormals->size() != instance.Geometry->m_vertexCount)))
        {
            throw std::logic_error("Ray queries require a mesh pipeline from this device.");
        }
        check(!instance.VertexUvs || instance.VertexUvs->size() == (instance.Geometry->m_vertexCount + 1u) / 2u);
        check((instance.Mask == kRhiSurfaceOverlayRayMask) == !instance.OverlayLayers.empty());
        m_framePasses.RayInstances.push_back(instance);
    }

    void RhiFrame::AddVertexUpdate(RhiVertexUpdate update)
    {
        check(m_recording);
        const auto& mesh = update.Geometry;
        const bool compute = !update.Edits.empty();
        if (!mesh || mesh->m_deviceIdentity != m_deviceIdentity || !mesh->m_dynamic || !update.Revision ||
            compute != update.Vertices.empty() || (!mesh->m_uploadedRevision && update.Vertices.size() != mesh->m_vertexCount))
        {
            throw std::invalid_argument("Invalid dynamic mesh update.");
        }
        uint32_t end = 0;
        std::size_t total = 0;
        for (const auto range : update.Ranges)
        {
            if (!range.Count || range.First < end || range.First >= mesh->m_vertexCount ||
                range.Count > mesh->m_vertexCount - range.First)
            {
                throw std::invalid_argument("Invalid dynamic mesh range.");
            }
            end = range.First + range.Count;
            total += range.Count;
        }
        // Each thread must own a distinct, complete fan. A second writer
        // following the same corner chain would race the first one.
        uint32_t next = 0;
        for (const auto& edit : update.Edits)
        {
            if (edit.FirstCorner < next || edit.FirstCorner >= mesh->m_dynamicHeads.size() ||
                !mesh->m_dynamicHeads[edit.FirstCorner])
            {
                throw std::invalid_argument("Invalid dynamic mesh fan head.");
            }
            next = edit.FirstCorner + 1;
        }
        if (!total || (!compute && total != update.Vertices.size()))
        {
            throw std::invalid_argument("Dynamic mesh upload size mismatch.");
        }
        for (const auto& other : m_framePasses.VertexUpdates)
        {
            if (other.Geometry == mesh)
            {
                if (other.Revision != update.Revision)
                {
                    throw std::logic_error("One mesh cannot have two revisions in a frame.");
                }
                return;
            }
        }
        m_framePasses.VertexUpdates.push_back(std::move(update));
    }

    void RhiFrame::AddSkinning(const RhiSkinningJob& job)
    {
        check(m_recording && job.Geometry && job.Geometry->m_deviceIdentity == m_deviceIdentity &&
            job.Geometry->m_skinPaletteBytes != 0 && job.Geometry->m_skinPaletteBytes == job.Palette.size() &&
            job.PaletteOwner && job.Revision != 0);
        m_framePasses.Skinning.push_back(job);
    }

    uint32_t RhiFrame::AddSurfaceMaterial(RhiRaySurfaceRow header, std::span<const RhiRaySurfaceRow> values)
    {
        check(m_recording);
        auto& rows = m_framePasses.SurfaceMaterials;
        if (values.size() >= std::numeric_limits<uint32_t>::max() - rows.size())
        {
            throw std::length_error("Surface material buffer exceeds its addressable size.");
        }
        const auto first = static_cast<uint32_t>(rows.size());
        rows.push_back(header);
        rows.insert(rows.end(), values.begin(), values.end());
        return first;
    }

    void RhiFrame::CancelFrame() noexcept
    {
        m_framePasses.DepthMap.Commands.clear();
        for (auto& pass : m_framePasses.OpaqueScenePasses)
        {
            pass.Target.reset();
            pass.Commands.clear();
        }
        m_framePasses.OpaqueScenePassCount = 0;
        m_framePasses.SceneColor.clear();
        m_framePasses.SceneColorTarget.reset();
        m_framePasses.PostProcess.clear();
        m_framePasses.GBuffer.clear();
        m_framePasses.UsesGBuffer = false;
        m_framePasses.Overlay.clear();
        m_framePasses.TexturePasses.clear();
        m_framePasses.Profiler.reset();
        for (auto& effect : m_framePasses.LightingEffects)
        {
            effect.clear();
        }
        m_framePasses.RayInstances.clear();
        m_framePasses.Skinning.clear();
        m_framePasses.VertexUpdates.clear();
        m_framePasses.SurfaceMaterials.clear();
        m_recording = false;
    }
}
