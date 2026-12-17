#include "StaticMeshRenderer.h"
#include "BuildConfig.h"
#if LIBE_WITH_TOON_RENDERING
#include "ToonOutline.h"
#endif
#include "RhiFrame.h"
#include "RhiPreparationTimer.h"
#include "RhiDevice.h"
#include "LightingEffectPass.h"
#include "PlatformDefines.h"
#include "DeferredLightingVertex.generated.h"
#include "DeferredCompositePixel.generated.h"
#include "SelectionOutlinePixel.generated.h"
#include "StaticMeshVertex.generated.h"
#include "StaticMeshPixel.generated.h"
#include "ProjectedDecalVertex.generated.h"
#include "ProjectedDecalPixel.generated.h"
#include "Skinning.generated.h"
#include "RayTransparencyPixel.generated.h"
#include "RaySurfacePixel.generated.h"
#include "TransparencyCompositePixel.generated.h"
#include "CopyOpaquePixel.generated.h"
#if PLATFORM_WINDOWS
#include "DynamicMesh.generated.h"
#include "RayShadowRefinementPixel.generated.h"
#include "AdaptiveCompositePixel.generated.h"
#endif
#if PLATFORM_MACOS || PLATFORM_IOS
#include "TransparencyCompute.generated.h"
#else
#include "DeferredRayDispatch.generated.h"
#endif

#include <algorithm>
#include <bit>
#include <cmath>
#include <functional>
#include <iostream>
#include <iterator>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace libe
{
    namespace
    {
        constexpr uint32_t kGeometrySelectedBit = 1u << 16;
        constexpr uint32_t kOutlineSizeDeficitShift = 17;
        // These bits share the composite's packed lighting flags. Keep in sync with StaticMesh.hlsl.
#if LIBE_WITH_TOON_RENDERING
        constexpr uint32_t kLegacyOutlineBit = 1u << 15;
        constexpr uint32_t kOutlineWidthShift = 16;
#endif
        constexpr uint32_t kAdaptiveShadowBit = 1u << 20;

        constexpr std::array kDefaultMeshColor
        {
            0.72f, 0.22f, 0.055f,
        };

        std::vector<RhiSkinVertex> MakeSkinVertices(const SkeletalMeshData& skin, std::span<const uint32_t> indices)
        {
            std::vector<RhiSkinVertex> vertices;
            const auto& geometry = skin.Geometry;
            vertices.reserve(indices.size());
            for (const auto index : indices)
            {
                const auto uv = geometry.Uv0.empty() ? Vector2f() : geometry.Uv0[index];
                const auto& influence = skin.Influences[index];
                vertices.push_back(RhiSkinVertex
                {
                    .Position = geometry.Positions[index].Values,
                    .U = uv[0],
                    .Normal = geometry.Normals[index].Values,
                    .V = uv[1],
                    .Joints = influence.Joints,
                    .Weights = influence.Weights.Values,
                });
            }
            return vertices;
        }

        struct MeshDraw
        {
            const StaticMeshInstance& Instance;
            Matrix4x4f LocalToWorld;
            const Transformf& Transform;
            const std::shared_ptr<RhiPipeline>& Pipeline;
            uint32_t VertexCount;
            const StaticMeshSurface* Surface;
            uint32_t MaterialRow;
            bool IsSelected;
            std::size_t OutlineGroup = 0;
            uint32_t FaceShadowGroup = 0;
            std::optional<Matrix3x3f> NormalToWorld = std::nullopt;
            std::shared_ptr<RhiTexture> SceneTexture = nullptr;
            std::shared_ptr<RhiTexture> RayColors = nullptr;
        };

#if LIBE_WITH_TOON_RENDERING
        struct ToonOutlineBounds
        {
            Vector3f Minimum = Vector3f(std::numeric_limits<float>::infinity());
            Vector3f Maximum = Vector3f(-std::numeric_limits<float>::infinity());
        };

#endif
        struct TranslucentDraw
        {
            MeshDraw Draw;
            Vector3f Center;
        };

        struct RayOverlayGroup
        {
            const StaticMeshInstance* Source;
            RhiRayInstance Ray;
        };

        RhiVertex ExpandCorner(const DynamicMeshSnapshot& snapshot, uint32_t corner)
        {
            const auto& mesh = snapshot.Source->Geometry;
            const auto& page = *snapshot.Pages[corner / DynamicMeshPage::kSize];
            const auto offset = corner % DynamicMeshPage::kSize;
            const auto uv = mesh.Uv0.empty() ? Vector2f() : mesh.Uv0[mesh.Indices[corner]];
            return RhiVertex
            {
                .Position = page.Positions[offset].Values,
                .Color = {uv[0], uv[1], 0.0f},
                .Normal = page.Normals[offset].Values,
            };
        }

        void RecordVertexUpdates(RhiFrame& target, const std::shared_ptr<RhiPipeline>& pipeline,
            const DynamicMeshSnapshot& snapshot)
        {
            const auto uploaded = pipeline->GetUploadedRevision();
            if (uploaded == snapshot.Revision)
            {
                return;
            }
            const detail::PreparationTimer updates(&RhiRenderPreparation::VertexUpdateMs);
            // A deliberately replayed older packet must restore even pages that
            // were modified only after the captured revision.
            const auto base = uploaded < snapshot.Revision ? uploaded : 0;
            RhiVertexUpdate update
            {
                .Geometry = pipeline,
                .Revision = snapshot.Revision,
                .PositionsChanged = snapshot.PositionRevision > base,
                .Ranges = {},
                .Vertices = {},
            };
            const auto count = static_cast<uint32_t>(snapshot.Source->Geometry.Indices.size());
            for (uint32_t i = 0; i < snapshot.Pages.size(); ++i)
            {
                if (snapshot.Pages[i]->Revision <= base)
                {
                    continue;
                }
                const auto first = i * DynamicMeshPage::kSize;
                const auto size = std::min(DynamicMeshPage::kSize, count - first);
                if (!update.Ranges.empty() && update.Ranges.back().First + update.Ranges.back().Count == first)
                {
                    update.Ranges.back().Count += size;
                }
                else
                {
                    update.Ranges.push_back({first, size});
                }
            }

            if (base && snapshot.Source->PreferCompute)
            {
                for (const auto range : update.Ranges)
                {
                    for (uint32_t i = range.First; i < range.First + range.Count; ++i)
                    {
                        const auto& page = *snapshot.Pages[i / DynamicMeshPage::kSize];
                        const auto slot = i % DynamicMeshPage::kSize;
                        if (page.FanRevisions[slot] > base)
                        {
                            const bool shared = (page.SharedFans & (1u << slot)) != 0;
                            update.Edits.push_back({i, page.Positions[slot].Values,
                                shared ? std::optional(page.Normals[slot].Values) : std::nullopt});
                        }
                    }
                }
                target.AddVertexUpdate(std::move(update));
                return;
            }

            std::size_t total = 0;
            for (const auto range : update.Ranges)
            {
                total += range.Count;
            }
            update.Vertices.reserve(total);
            for (const auto range : update.Ranges)
            {
                for (uint32_t i = 0; i < range.Count; ++i)
                {
                    update.Vertices.push_back(ExpandCorner(snapshot, range.First + i));
                }
            }
            target.AddVertexUpdate(std::move(update));
        }

        bool IsTranslucent(const StaticMeshInstance& mesh)
        {
            return mesh.Surface && mesh.Surface->IsTranslucent;
        }

        bool IsSurfaceOverlay(const StaticMeshInstance& mesh)
        {
            return IsTranslucent(mesh) && mesh.Surface->SamplesBaseColorTexture;
        }

        bool IsVisibleInView(const StaticMeshInstance& instance, std::size_t viewIndex) noexcept
        {
            return instance.VisibleInViews.empty() || instance.VisibleInViews[viewIndex] != 0;
        }

        bool HasDirectView(const StaticMeshInstance& instance) noexcept
        {
            return instance.VisibleInViews.empty() || std::ranges::any_of(instance.VisibleInViews, [](uint8_t visible)
            {
                return visible != 0;
            });
        }

        bool HasSameSkinPose(const StaticMeshInstance& a, const StaticMeshInstance& b)
        {
            if (!a.Deformation || !b.Deformation)
            {
                return a.Deformation == b.Deformation;
            }

            return a.DeformationSource->Skin == b.DeformationSource->Skin &&
                (a.Deformation == b.Deformation || a.Deformation->Palette == b.Deformation->Palette);
        }

        void WriteMatrix(const Matrix4x4f& matrix, std::span<float, 16> output)
        {
            for (std::size_t row = 0; row < 4; ++row)
            {
                std::copy_n(matrix[row].Values.begin(), 4, output.begin() + row * 4);
            }
        }

        bool HasInvertibleScale(const StaticMeshInstance& instance)
        {
            if (instance.WorldMatrix)
            {
                const float determinant = instance.WorldMatrix->Determinant();
                return std::isfinite(determinant) && determinant != 0.0f;
            }
            return std::ranges::all_of(instance.Transform.Scale.Values, [](float scale)
            {
                return scale != 0.0f;
            });
        }

        Matrix3x3f GetNormalToWorld(const Matrix4x4f& world)
        {
            const auto row = [&](std::size_t index)
            {
                return Vector3<double>(world[index][0], world[index][1], world[index][2]);
            };
            const auto a = row(0);
            const auto b = row(1);
            const auto c = row(2);
            const auto x = Vector3<double>::Cross(b, c);
            const auto y = Vector3<double>::Cross(c, a);
            const auto z = Vector3<double>::Cross(a, b);
            const double magnitude = std::max({std::abs(x[0]), std::abs(x[1]), std::abs(x[2]),
                std::abs(y[0]), std::abs(y[1]), std::abs(y[2]), std::abs(z[0]), std::abs(z[1]), std::abs(z[2])});
            if (!(magnitude > 0.0))
            {
                return Matrix3x3f();
            }

            const double factor = std::copysign(1.0 / magnitude, Vector3<double>::Dot(a, x));
            return Matrix3x3f(static_cast<float>(x[0] * factor), static_cast<float>(x[1] * factor),
                static_cast<float>(x[2] * factor), static_cast<float>(y[0] * factor), static_cast<float>(y[1] * factor),
                static_cast<float>(y[2] * factor), static_cast<float>(z[0] * factor), static_cast<float>(z[1] * factor),
                static_cast<float>(z[2] * factor));
        }

        float PackNormalPair(float first, float second) noexcept
        {
            const auto low = static_cast<uint32_t>(std::lround(first * 2047.0f)) & 4095u;
            const auto high = static_cast<uint32_t>(std::lround(second * 2047.0f)) & 4095u;
            return static_cast<float>(low | (high << 12));
        }

        RhiViewport GetOutlineBounds(const StaticMeshView& view, std::size_t viewIndex, std::span<const MeshDraw> draws,
            std::span<const EffectGeometry> geometry)
        {
            const auto viewport = view.Viewport;
            const auto width = static_cast<float>(viewport.Width);
            const auto height = static_cast<float>(viewport.Height);
            Vector2f minimum(width, height);
            Vector2f maximum(0.0f, 0.0f);
            for (std::size_t index = 0; index < draws.size(); ++index)
            {
                if (!draws[index].IsSelected || !IsVisibleInView(draws[index].Instance, viewIndex))
                {
                    continue;
                }

                const auto& mesh = geometry[index];
                const auto localToClip = mesh.LocalToWorld * view.WorldToClip;
                for (uint32_t corner = 0; corner < 8; ++corner)
                {
                    const auto clip = localToClip.TransformVector(Vector4f(
                        (corner & 1) ? mesh.Maximum[0] : mesh.Minimum[0],
                        (corner & 2) ? mesh.Maximum[1] : mesh.Minimum[1],
                        (corner & 4) ? mesh.Maximum[2] : mesh.Minimum[2], 1.0f));
                    if (clip[3] <= 0.0f)
                    {
                        // Perspective bounds may extend past the viewport when the box crosses the eye plane.
                        return viewport;
                    }
                    const auto x = std::clamp((clip[0] / clip[3] * 0.5f + 0.5f) * width, 0.0f, width);
                    const auto y = std::clamp((0.5f - clip[1] / clip[3] * 0.5f) * height, 0.0f, height);
                    minimum[0] = std::min(minimum[0], x);
                    minimum[1] = std::min(minimum[1], y);
                    maximum[0] = std::max(maximum[0], x);
                    maximum[1] = std::max(maximum[1], y);
                }
            }

            if (minimum[0] > maximum[0] || minimum[1] > maximum[1])
            {
                return {};
            }

            constexpr float kOutlineRadiusPixels = 2.0f;
            const auto left = static_cast<uint32_t>(std::max(0.0f, std::floor(minimum[0] - kOutlineRadiusPixels)));
            const auto top = static_cast<uint32_t>(std::max(0.0f, std::floor(minimum[1] - kOutlineRadiusPixels)));
            const auto right = static_cast<uint32_t>(std::min(width, std::ceil(maximum[0] + kOutlineRadiusPixels)));
            const auto bottom = static_cast<uint32_t>(std::min(height, std::ceil(maximum[1] + kOutlineRadiusPixels)));
            return RhiViewport
            {
                viewport.X + left, viewport.Y + top, right - left, bottom - top,
            };
        }

        void RecordGeometry(RhiFrame& target, const StaticMeshView& view, const MeshDraw& draw,
            uint32_t outlineSizeDeficit = 0, const RhiDrawConstants* camera = nullptr, bool reflectionsEnabled = false)
        {
            RhiDrawConstants constants
            {
            };
            WriteMatrix(draw.LocalToWorld * view.WorldToClip, std::span(constants).first<16>());
            const bool samplesScene = draw.Surface && draw.Surface->SamplesOpaqueScene;
            if (samplesScene)
            {
                // SceneVertex reconstructs the redundant clip W coefficients and the normal
                // transform. Store both inverse view-projection axes at full precision.
                check(camera);
                for (std::size_t row = 0; row < 3; ++row)
                {
                    constants[row * 4 + 3] = (*camera)[row];
                    constants[16 + row] = (*camera)[4 + row];
                }
                const auto& viewport = view.Viewport;
                check(viewport.X < 32768 && viewport.Y < 32768 && viewport.Width < 32768 && viewport.Height < 32768);
                constants[19] = (reflectionsEnabled ? 1.0f : -1.0f) * (3.0f + view.DepthProjection[2]);
                constants[20] = std::bit_cast<float>(viewport.X | (viewport.Width << 15));
                constants[21] = std::bit_cast<float>(viewport.Y | (viewport.Height << 15));
                constants[22] = view.DepthProjection[0];
            }
            else if (draw.NormalToWorld)
            {
                // Keep the affine normal matrix within the Vulkan push-constant budget.
                const auto& normal = *draw.NormalToWorld;
                constants[16] = normal[0][0];
                constants[17] = normal[1][1];
                constants[18] = normal[2][2];
                constants[19] = 2.0f; // Outside the range of a unit quaternion.
                constants[20] = PackNormalPair(normal[0][1], normal[0][2]);
                constants[21] = PackNormalPair(normal[1][0], normal[1][2]);
                constants[22] = PackNormalPair(normal[2][0], normal[2][1]);
            }
            else
            {
                // The shared factor keeps reciprocals finite for tiny scales and cancels when normalizing.
                float scaleFactor = 1.0f;
                for (const auto scale : draw.Transform.Scale.Values)
                {
                    if (scale != 0.0f)
                    {
                        scaleFactor = std::min(scaleFactor, std::abs(scale));
                    }
                }
                const auto rotation = draw.Transform.Rotation.Normalized();
                for (std::size_t axis = 0; axis < 3; ++axis)
                {
                    constants[16 + axis] = rotation.Vector_[axis];
                    const auto scale = draw.Transform.Scale[axis];
                    constants[20 + axis] = scale != 0.0f ? scaleFactor / scale : 0.0f;
                }
                constants[19] = rotation.W;
            }
            constexpr uint32_t kGeometryConstants = 24;
            const auto reflectance = draw.Surface ? draw.Surface->Reflectance : SurfaceReflectance();
            const auto roughness = static_cast<uint32_t>(std::round(reflectance.Roughness * 255.0f));
            const auto metallic = static_cast<uint32_t>(std::round(reflectance.Metallic * 255.0f));
            const uint32_t selection = view.ShowsSelectionOutline && draw.IsSelected ? kGeometrySelectedBit : 0u;
            const auto surfaceFlags = draw.Surface && draw.Surface->ReceivesFaceShadow
                ? draw.FaceShadowGroup : (roughness | (metallic << 8));
            const auto packed = static_cast<float>(surfaceFlags | selection | (outlineSizeDeficit << kOutlineSizeDeficitShift));
            // The sign bit marks camera-only G-buffer pixels while preserving the 24 bits of draw flags.
            constants[23] = samplesScene ? view.DepthProjection[1] :
                (draw.Instance.IsCameraOnly && !IsTranslucent(draw.Instance) ? -packed : packed);
            if (draw.Surface)
            {
                constants[kGeometryConstants] = std::bit_cast<float>(draw.MaterialRow);
            }
            if (samplesScene)
            {
                std::copy_n(camera->begin() + 16, 3, constants.begin() + 25);
                std::copy_n(camera->begin() + 20, 3, constants.begin() + 28);
            }

            std::shared_ptr<RhiRayTransparencyInputs> receiver;
            if (draw.RayColors)
            {
                receiver = std::make_shared<RhiRayTransparencyInputs>();
                receiver->SceneColor = draw.SceneTexture;
                auto& extra = receiver->SurfaceConstants;
                std::copy_n(camera->begin() + 16, 8, extra.begin());
                std::copy_n(camera->begin() + 28, 3, extra.begin() + 8);
                extra[11] = static_cast<float>(draw.Surface->RayId);
            }
            target.Draw(RhiDrawCommand
            {
                .Pipeline = draw.Pipeline,
                .Constants = constants,
                .ConstantCount = samplesScene ? static_cast<uint32_t>(constants.size()) :
                    kGeometryConstants + static_cast<uint32_t>(draw.Surface != nullptr),
                .VertexCount = draw.VertexCount,
                .Viewport = view.Viewport,
                .Texture = draw.RayColors ? draw.RayColors : draw.SceneTexture,
                .RayTransparency = std::move(receiver),
            });
        }

        void RecordRasterTransparency(RhiFrame& target, std::span<const StaticMeshView> views,
            std::span<const TranslucentDraw> draws, std::span<const RhiDrawConstants> cameras, bool reflectionsEnabled)
        {
            std::vector<std::pair<float, const MeshDraw*>> order;
            order.reserve(draws.size());
            for (std::size_t index = 0; index < views.size(); ++index)
            {
                const auto& view = views[index];
                order.clear();
                for (const auto& item : draws)
                {
                    if (!IsVisibleInView(item.Draw.Instance, index))
                    {
                        continue;
                    }
                    const auto& center = item.Center.Values;
                    const auto clip = view.WorldToClip.TransformVector(Vector4f(center[0], center[1], center[2], 1.0f));
                    order.emplace_back(clip[2], &item.Draw);
                }
                std::ranges::stable_sort(order, std::ranges::greater(), &std::pair<float, const MeshDraw*>::first);
                for (const auto& item : order)
                {
                    RecordGeometry(target, view, *item.second, 0, &cameras[index], reflectionsEnabled);
                }
            }
        }
    }

    StaticMeshRenderer::StaticMeshRenderer() = default;
    StaticMeshRenderer::~StaticMeshRenderer() noexcept = default;

    void StaticMeshRenderer::RemoveExpiredMeshes()
    {
        const detail::PreparationTimer cleanup(&RhiRenderPreparation::CacheCleanupMs);
        const auto removed = std::erase_if(m_meshes, [](const auto& entry)
        {
            return entry.second.Source.expired();
        });
        if (auto* stats = detail::PreparationCapture::Current())
        {
            stats->MeshEvictions += static_cast<uint32_t>(removed);
        }
        for (auto& entry : m_meshes)
        {
            std::erase_if(entry.second.Surfaces, [](const auto& surface)
            {
                return surface.second.PixelShader.expired() || (surface.first.second && surface.second.Texture.expired());
            });
        }
        std::erase_if(m_colorTextures, [](const auto& entry)
        {
            return entry.first.expired() || entry.second.expired();
        });
        std::erase_if(m_decalTextures, [](const auto& entry)
        {
            return entry.first.expired();
        });
        std::erase_if(m_rayColorRegions, [](const auto& entry)
        {
            return entry.second.Source.expired();
        });
    }

    StaticMeshRenderer::MeshEntry& StaticMeshRenderer::GetMesh(RhiDevice& device, const StaticMeshInstance& instance)
    {
        const auto& pose = instance.Deformation;
        const bool partial = instance.Dynamic && device.GetInfo().SupportsDynamicMeshUpdates;
        // Unsupported devices cache a complete immutable expansion per section revision.
        const auto source = pose ? std::shared_ptr<const void>(instance.DeformationSource) :
            (instance.Dynamic && !partial ? std::shared_ptr<const void>(instance.Dynamic) :
                std::shared_ptr<const void>(instance.Mesh));
        const auto* identity = source.get();
        const auto found = m_meshes.find(identity);
        auto* stats = detail::PreparationCapture::Current();
        if (found != m_meshes.end())
        {
            if (stats)
            {
                ++stats->MeshHits;
            }
            if (instance.Dynamic)
            {
                found->second.Minimum = instance.Dynamic->Minimum;
                found->second.Maximum = instance.Dynamic->Maximum;
            }
            return found->second;
        }

        const detail::PreparationTimer miss(&RhiRenderPreparation::MeshMissMs);
        if (stats)
        {
            ++stats->MeshMisses;
        }
        detail::PreparationTimer expansion(&RhiRenderPreparation::VertexExpansionMs);
        const auto& positions = instance.Mesh->Positions;
        const auto& indices = instance.Mesh->Indices;
        const auto& normals = instance.Mesh->Normals;
        if (indices.size() > std::numeric_limits<uint32_t>::max())
        {
            throw std::length_error("Static mesh exceeds the draw vertex limit.");
        }

        Vector3f minimum(std::numeric_limits<float>::infinity());
        Vector3f maximum(-std::numeric_limits<float>::infinity());
        for (const auto& position : positions)
        {
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                minimum[axis] = std::min(minimum[axis], position[axis]);
                maximum[axis] = std::max(maximum[axis], position[axis]);
            }
        }

        std::shared_ptr<std::vector<RhiRaySurfaceRow>> vertexUvs;
        const auto& uvs = instance.Mesh->Uv0;
        if ((device.GetInfo().SupportsRayQuery || device.GetInfo().SupportsRayDispatch) && !uvs.empty())
        {
            vertexUvs = std::make_shared<std::vector<RhiRaySurfaceRow>>((indices.size() + 1) / 2);
            for (std::size_t vertex = 0; vertex < indices.size(); ++vertex)
            {
                const auto& uv = uvs[indices[vertex]];
                auto& row = (*vertexUvs)[vertex / 2];
                row[(vertex % 2) * 2] = uv[0];
                row[(vertex % 2) * 2 + 1] = uv[1];
            }
        }

        if (pose)
        {
            const auto vertices = MakeSkinVertices(*instance.DeformationSource->Skin, indices);

            expansion.Stop();
            static_assert(sizeof(Matrix4x4f) == 64);
            auto pipeline = std::make_shared<RhiPipeline>();
            pipeline->Initialize(device, RhiPipelineDesc
            {
                .VertexShader = std::as_bytes(std::span(shaders::kStaticMeshVertex)),
                .PixelShader = std::as_bytes(std::span(shaders::kStaticMeshPixel)),
                .DepthTest = true,
                .UsesVertexNormal = true,
                .WritesGBuffer = true,
                .Skinning =
                {
                    .Vertices = vertices,
                    .Shader = std::as_bytes(std::span(shaders::kSkinning)),
                    .PaletteBytes = static_cast<uint32_t>(pose->Palette.size() * sizeof(Matrix4x4f)),
                },
            });
            return m_meshes.emplace(identity, MeshEntry
            {
                .Source = instance.DeformationSource,
                .Pipeline = std::move(pipeline),
                .Surfaces = {},
                .VertexNormals = nullptr,
                .VertexUvs = std::move(vertexUvs),
                .VertexCount = static_cast<uint32_t>(vertices.size()),
                .Minimum = minimum,
                .Maximum = maximum,
            }).first->second;
        }

        if (partial)
        {
            auto pipeline = std::make_shared<RhiPipeline>();
            const auto count = static_cast<uint32_t>(indices.size());
            std::vector<uint32_t> cornerIds;
            std::span<const std::byte> shader;
#if PLATFORM_WINDOWS
            if (instance.Dynamic->Source->PreferCompute)
            {
                shader = std::as_bytes(std::span(shaders::kDynamicMesh));
                cornerIds.reserve(count);
                for (const auto index : indices)
                {
                    cornerIds.push_back(instance.Dynamic->Source->SourceVertexIds[index]);
                }
            }
#endif
            expansion.Stop();
            pipeline->Initialize(device, RhiPipelineDesc
            {
                .VertexShader = std::as_bytes(std::span(shaders::kStaticMeshVertex)),
                .PixelShader = std::as_bytes(std::span(shaders::kStaticMeshPixel)),
                .DepthTest = true,
                .UsesVertexNormal = true,
                .WritesGBuffer = true,
                .DynamicVertexCount = count,
                .DynamicShader = shader,
                .DynamicCornerIds = cornerIds,
            });
            return m_meshes.emplace(identity, MeshEntry
            {
                .Source = source,
                .Pipeline = std::move(pipeline),
                .Surfaces = {},
                .VertexNormals = nullptr,
                .VertexUvs = std::move(vertexUvs),
                .VertexCount = count,
                .Minimum = instance.Dynamic->Minimum,
                .Maximum = instance.Dynamic->Maximum,
            }).first->second;
        }

        // The current RHI consumes triangle lists. Reuse the expansion scratch and GPU storage.
        m_vertices.clear();
        m_vertices.reserve(indices.size());
        std::shared_ptr<std::vector<RhiRaySurfaceRow>> vertexNormals;
        if (device.GetInfo().SupportsRayQuery || device.GetInfo().SupportsRayDispatch)
        {
            vertexNormals = std::make_shared<std::vector<RhiRaySurfaceRow>>();
            vertexNormals->reserve(indices.size());
        }
        for (std::size_t triangle = 0; triangle < indices.size(); triangle += 3)
        {
            if (instance.Dynamic)
            {
                for (uint32_t corner = 0; corner < 3; ++corner)
                {
                    const auto vertex = ExpandCorner(*instance.Dynamic, static_cast<uint32_t>(triangle) + corner);
                    m_vertices.push_back(vertex);
                    if (vertexNormals)
                    {
                        vertexNormals->push_back({vertex.Normal[0], vertex.Normal[1], vertex.Normal[2], 0.0f});
                    }
                }
                continue;
            }
            Vector3f faceNormal;
            if (normals.empty())
            {
                const auto& a = positions[indices[triangle]];
                const auto& b = positions[indices[triangle + 1]];
                const auto& c = positions[indices[triangle + 2]];
                const auto cross = Vector3f::Cross(b - a, c - a);
                const float length = cross.Length();
                if (length > 0.0f && std::isfinite(length))
                {
                    faceNormal = cross / length;
                }
            }

            for (std::size_t corner = 0; corner < 3; ++corner)
            {
                const auto index = indices[triangle + corner];
                const auto& position = positions[index];
                const auto& normal = normals.empty() ? faceNormal : normals[index];
                const auto uv = instance.Mesh->Uv0.empty() ? Vector2f() : instance.Mesh->Uv0[index];
                m_vertices.push_back(
                {
                    .Position = position.Values,
                    // Mesh pipelines use the generic COLOR input slot for UV0.
                    .Color =
                    {
                        uv[0], uv[1], 0.0f,
                    },
                    .Normal = normal.Values,
                });
                if (vertexNormals)
                {
                    vertexNormals->push_back(
                    {
                        normal[0], normal[1], normal[2], 0.0f,
                    });
                }
            }
        }

        expansion.Stop();
        auto pipeline = std::make_shared<RhiPipeline>();
        pipeline->Initialize(device, RhiPipelineDesc
        {
            .Vertices = m_vertices,
            .VertexShader = std::as_bytes(std::span(shaders::kStaticMeshVertex)),
            .PixelShader = std::as_bytes(std::span(shaders::kStaticMeshPixel)),
            .DepthTest = true,
            .UsesVertexNormal = true,
            .WritesGBuffer = true,
        });
        return m_meshes.emplace(identity, MeshEntry
        {
            .Source = source,
            .Pipeline = std::move(pipeline),
            .Surfaces = {},
            .VertexNormals = std::move(vertexNormals),
            .VertexUvs = std::move(vertexUvs),
            .VertexCount = static_cast<uint32_t>(m_vertices.size()),
            .Minimum = instance.Dynamic ? instance.Dynamic->Minimum : minimum,
            .Maximum = instance.Dynamic ? instance.Dynamic->Maximum : maximum,
        }).first->second;
    }

    bool StaticMeshRenderer::PrepareOffsetMesh(RhiDevice& device, const StaticMeshInstance& instance, OffsetMesh& offset)
    {
        const auto& surface = *instance.Surface;
        const auto& pose = instance.Deformation;
        const auto source = pose ? std::shared_ptr<const void>(instance.DeformationSource) : instance.Mesh;
        const auto poseRows = pose ? pose->Palette.size() : 1;
        if (offset.Source.lock() != source || offset.Shader.lock() != surface.DeformationShader)
        {
            offset = OffsetMesh
            {
                .Source = source,
                .Shader = surface.DeformationShader,
                .Pipeline = nullptr,
            };
            try
            {
                const auto& mesh = GetMesh(device, instance);
                std::vector<RhiSkinVertex> vertices;
                if (pose)
                {
                    vertices = MakeSkinVertices(*instance.DeformationSource->Skin, instance.Mesh->Indices);
                }
                else
                {
                    const auto& geometry = *instance.Mesh;
                    vertices.reserve(geometry.Indices.size());
                    for (const auto index : geometry.Indices)
                    {
                        const auto uv = geometry.Uv0.empty() ? Vector2f() : geometry.Uv0[index];
                        const auto& normal = (*mesh.VertexNormals)[vertices.size()];
                        vertices.push_back(RhiSkinVertex
                        {
                            .Position = geometry.Positions[index].Values,
                            .U = uv[0],
                            .Normal = {normal[0], normal[1], normal[2]},
                            .V = uv[1],
                            .Joints = {},
                            .Weights = {},
                        });
                    }
                }

                auto pipeline = std::make_shared<RhiPipeline>();
                pipeline->Initialize(device, RhiPipelineDesc
                {
                    .VertexShader = std::as_bytes(std::span(shaders::kStaticMeshVertex)),
                    .PixelShader = std::as_bytes(std::span(shaders::kStaticMeshPixel)),
                    .DepthTest = true,
                    .UsesVertexNormal = true,
                    .WritesGBuffer = true,
                    .Skinning =
                    {
                        .Vertices = vertices,
                        .Shader = *surface.DeformationShader,
                        .PaletteBytes = static_cast<uint32_t>(poseRows * sizeof(Matrix4x4f)),
                    },
                    .UsesSurfaceMaterials = true,
                });
                offset.Pipeline = std::move(pipeline);
            }
            catch (const std::exception& exception)
            {
                std::clog << "Translucent deformation pipeline: " << exception.what() << '\n';
            }
        }
        if (!offset.Pipeline)
        {
            return false;
        }

        const auto poseRevision = pose ? pose->Revision : 0;
        const auto& values = surface.VertexOffsetValues ? *surface.VertexOffsetValues : surface.Values;
        const auto reflectance = surface.VertexOffsetValues ? std::array<float, 2>{} :
            std::array{surface.Reflectance.Roughness, surface.Reflectance.Metallic};
        if (offset.Revision == 0 || offset.Values != values || offset.Reflectance != reflectance ||
            offset.PoseRevision != poseRevision)
        {
            offset.Values = values;
            offset.Reflectance = reflectance;
            offset.PoseRevision = poseRevision;
            ++offset.Revision;
        }
        return true;
    }

    std::shared_ptr<RhiTexture> StaticMeshRenderer::GetBaseColorTexture(RhiDevice& device,
        const std::shared_ptr<const ColorTexture>& source)
    {
        if (source)
        {
            if (const auto cached = m_colorTextures.find(source); cached != m_colorTextures.end())
            {
                if (auto texture = cached->second.lock())
                {
                    return texture;
                }
            }
        }
        else if (m_whiteTexture)
        {
            return m_whiteTexture;
        }

        constexpr std::array white
        {
            std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255},
        };
        auto texture = std::make_shared<RhiTexture>();
        texture->Initialize(device, RhiTextureDesc
        {
            .Width = source ? source->Pixels.GetWidth() : 1u,
            .Height = source ? source->Pixels.GetHeight() : 1u,
            .Pixels = source ? source->Pixels.GetPixels() : std::span<const std::byte>(white),
            .Format = RhiTextureFormat::Rgba8Srgb,
        });
        if (source)
        {
            m_colorTextures.insert_or_assign(source, texture);
        }
        else
        {
            m_whiteTexture = texture;
        }
        return texture;
    }

    void StaticMeshRenderer::PrepareRayColors(RhiDevice& device, std::span<const StaticMeshInstance> instances,
        std::span<const ProjectedDecal> decals)
    {
        std::vector<std::shared_ptr<const ColorTexture>> sources;
        for (const auto& instance : instances)
        {
            if (instance.IsVisibleInRayTracing && !instance.IsCameraOnly && instance.Surface && HasInvertibleScale(instance) &&
                instance.Surface->SamplesBaseColorTexture && instance.Surface->BaseColorTexture)
            {
                sources.push_back(instance.Surface->BaseColorTexture);
            }
        }
        for (const auto& decal : decals)
        {
            if (decal.ReceiverIndex < instances.size() && instances[decal.ReceiverIndex].IsVisibleInRayTracing && decal.Material.Texture)
            {
                sources.push_back(decal.Material.Texture);
            }
        }
        std::ranges::sort(sources, std::ranges::less{}, &std::shared_ptr<const ColorTexture>::get);
        sources.erase(std::unique(sources.begin(), sources.end()), sources.end());

        // Admit the same sources as a dense atlas, regardless of the cache's history.
        const auto dimension = std::bit_floor(device.GetInfo().MaxTextureDimension);
        const auto capacity = std::size_t(dimension) * dimension;
        std::size_t active = 0;
        std::size_t missing = 0;
        std::size_t hits = 0;
        const auto resident = [&](const auto& source)
        {
            const auto found = m_rayColorRegions.find(source.get());
            return found != m_rayColorRegions.end() && !found->second.Source.expired();
        };
        const auto dropped = std::erase_if(sources, [&](const auto& source)
        {
            const auto size = source->Pixels.GetPixels().size_bytes() / 4;
            if (size > capacity - active)
            {
                return true;
            }
            active += size;
            if (resident(source))
            {
                ++hits;
            }
            else
            {
                missing += size;
            }
            return false;
        });
        ensure(dropped == 0);

        // Keep at most 2 MiB of inactive texels (including slack/padding) and
        // cap metadata independently for scenes with many one-pixel textures.
        constexpr std::size_t kReserveTexels = 1024 * 1024 / 4;
        constexpr std::size_t kMaxIdleSources = 256;
        const auto allocated = std::size_t(m_rayColorWidth) * m_rayColorHeight;
        const auto used = std::size_t(m_rayColorWidth) * m_rayColorUsedRows;
        const bool reuse = m_rayColors && missing <= allocated - used &&
            allocated <= active + 2 * kReserveTexels && m_rayColorRegions.size() <= hits + kMaxIdleSources;
        if (reuse && missing == 0)
        {
            return;
        }

        const detail::PreparationTimer atlas(&RhiRenderPreparation::RayColorAtlasMs);
        if (active == 0)
        {
            m_rayColors = GetBaseColorTexture(device, nullptr);
            m_rayColorRegions.clear();
            m_rayColorWidth = m_rayColorHeight = m_rayColorUsedRows = 0;
            return;
        }

        // Append only to untouched rows. Even a recorded, unsubmitted draw can
        // still sample every previous offset. Compaction always uses a new texture.
        const auto width = reuse ? m_rayColorWidth :
            std::bit_ceil(static_cast<uint32_t>(std::min<std::size_t>(dimension, active)));
        const auto firstRow = reuse ? m_rayColorUsedRows : 0u;
        const auto count = reuse ? missing : active;
        const auto rows = static_cast<uint32_t>((count + width - 1) / width);
        const auto spare = std::min(std::max(rows / 8, 1u), static_cast<uint32_t>(kReserveTexels / width));
        const auto uploadRows = reuse ? rows : std::min(dimension, rows + spare);
        std::vector<std::byte> pixels(std::size_t(width) * uploadRows * 4);
        decltype(m_rayColorRegions) regions;
        uint32_t offset = 0;
        for (const auto& source : sources)
        {
            if (reuse && resident(source))
            {
                continue;
            }

            const auto& image = source->Pixels;
            regions.emplace(source.get(), RayColorRegion
            {
                .Source = source,
                .Texels = {firstRow * width + offset + 1u, image.GetWidth(), image.GetHeight()},
            });
            std::ranges::copy(image.GetPixels(), pixels.begin() + std::size_t(offset) * 4);
            offset += image.GetWidth() * image.GetHeight();
        }

        if (auto* stats = detail::PreparationCapture::Current())
        {
            stats->RayColorAtlasBytes += pixels.size();
        }
        if (reuse)
        {
            m_rayColors->Update(RhiTextureRegion
            {
                .Y = firstRow,
                .Width = width,
                .Height = rows,
                .Pixels = pixels,
            });
            for (auto& [key, region] : regions)
            {
                m_rayColorRegions.insert_or_assign(key, std::move(region));
            }
        }
        else
        {
            auto texture = std::make_shared<RhiTexture>();
            texture->Initialize(device, RhiTextureDesc
            {
                .Width = width,
                .Height = uploadRows,
                .Pixels = pixels,
                .Format = RhiTextureFormat::Rgba8Srgb,
            });
            m_rayColors = std::move(texture);
            m_rayColorRegions = std::move(regions);
            m_rayColorWidth = width;
            m_rayColorHeight = uploadRows;
        }
        m_rayColorUsedRows = firstRow + rows;
    }

    const std::shared_ptr<RhiPipeline>& StaticMeshRenderer::GetSurfacePipeline(RhiDevice& device, MeshEntry& mesh,
        const StaticMeshSurface& surface, bool raySurface)
    {
        // Each loaded Shader owns a unique pixel binary paired with its optional vertex stage.
        const auto identity = std::pair(surface.PixelShader.get(), surface.BaseColorTexture.get());
        const auto found = mesh.Surfaces.find(identity);
        if (found != mesh.Surfaces.end() && found->second.RaySurface == raySurface &&
            !found->second.PixelShader.expired() && (!identity.second || !found->second.Texture.expired()))
        {
            return found->second.Pipeline;
        }

        auto pipeline = std::make_shared<RhiPipeline>();
        pipeline->Initialize(device, RhiPipelineDesc
        {
            .Vertices = std::span<const RhiVertex>(),
            .VertexShader = surface.VertexShader ? std::span<const std::byte>(*surface.VertexShader) :
                std::as_bytes(std::span(shaders::kStaticMeshVertex)),
            .PixelShader = raySurface ? std::as_bytes(std::span(shaders::kRaySurfacePixel)) :
                std::span<const std::byte>(*surface.PixelShader),
            .AlphaBlend = surface.IsTranslucent,
            .SamplesTexture = surface.SamplesOpaqueScene,
            .Textures =
            {
                surface.SamplesBaseColorTexture ? GetBaseColorTexture(device, surface.BaseColorTexture) : nullptr,
            },
            .DepthTest = !surface.IsTranslucent,
            .UsesVertexNormal = true,
            .WritesGBuffer = !surface.IsTranslucent,
            .SamplesGBuffer = surface.IsTranslucent,
            .SamplesRayScene = raySurface,
            .WritesHdrSceneColor = surface.IsTranslucent,
            .PixelEntryPoint = raySurface ? "RaySurfacePixel" : surface.IsTranslucent ? "TranslucentPixel" : "GBufferPixel",
            .GeometrySource = mesh.Pipeline,
            .UsesSurfaceMaterials = true,
        });
        return mesh.Surfaces.insert_or_assign(identity, SurfacePipeline
        {
            .PixelShader = surface.PixelShader,
            .Texture = surface.BaseColorTexture,
            .Pipeline = std::move(pipeline),
            .RaySurface = raySurface,
        }).first->second.Pipeline;
    }

    void StaticMeshRenderer::RecordProjectedDecals(RhiDevice& device, RhiFrame& target, std::span<const StaticMeshView> views,
        std::span<const StaticMeshInstance> instances, std::span<const ProjectedDecal> decals)
    {
        for (const auto& decal : decals)
        {
            check(decal.ReceiverIndex < instances.size());
            const auto& receiver = instances[decal.ReceiverIndex];
            const auto& tint = decal.Material.Tint.Values;
            if (receiver.DeformationSource || IsTranslucent(receiver) || !HasDirectView(receiver) ||
                tint[3] <= 0.0f || !std::ranges::all_of(tint, [](float channel)
                {
                    return std::isfinite(channel);
                }))
            {
                continue;
            }

            auto& mesh = GetMesh(device, receiver);
            if (!mesh.ProjectedDecalPipeline)
            {
                auto pipeline = std::make_shared<RhiPipeline>();
                pipeline->Initialize(device, RhiPipelineDesc
                {
                    .VertexShader = std::as_bytes(std::span(shaders::kProjectedDecalVertex)),
                    .PixelShader = std::as_bytes(std::span(shaders::kProjectedDecalPixel)),
                    .AlphaBlend = true,
                    .SamplesTexture = true,
                    .UsesVertexNormal = true,
                    .SamplesGBuffer = true,
                    .WritesHdrSceneColor = true,
                    .GeometrySource = mesh.Pipeline,
                });
                mesh.ProjectedDecalPipeline = std::move(pipeline);
            }

            const auto& source = decal.Material.Texture;
            const auto cached = m_decalTextures.find(source);
            const auto texture = cached != m_decalTextures.end() ? cached->second : GetBaseColorTexture(device, source);
            if (source && cached == m_decalTextures.end())
            {
                m_decalTextures.emplace(source, texture);
            }

            const auto localToWorld = receiver.WorldMatrix ? *receiver.WorldMatrix : receiver.Transform.GetMatrix();
            const auto localToProjector = localToWorld * decal.WorldToProjector;
            RhiDrawConstants constants{};
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                for (std::size_t row = 0; row < 4; ++row)
                {
                    constants[16 + axis * 4 + row] = localToProjector[row][axis];
                }
            }
            std::ranges::copy(tint, constants.begin() + 28);

            for (std::size_t index = 0; index < views.size(); ++index)
            {
                if (!IsVisibleInView(receiver, index))
                {
                    continue;
                }
                const auto& view = views[index];
                WriteMatrix(localToWorld * view.WorldToClip, std::span(constants).first<16>());
                target.Draw(RhiDrawCommand
                {
                    .Pipeline = mesh.ProjectedDecalPipeline,
                    .Constants = constants,
                    .ConstantCount = static_cast<uint32_t>(constants.size()),
                    .VertexCount = mesh.VertexCount,
                    .Viewport = view.Viewport,
                    .Texture = texture,
                });
            }
        }
    }

    void StaticMeshRenderer::Record(RhiDevice& device, RhiFrame& target, std::span<const StaticMeshView> views,
        std::span<const StaticMeshInstance> instances, const DirectionalLight& sourceLight, const RenderSettings& settings,
        std::span<const ProjectedDecal> decals)
    {
        if (instances.empty() || views.empty())
        {
            return;
        }

        const detail::PreparationTimer record(&RhiRenderPreparation::MeshRecordMs);
        PreparePipelines(device, settings);
        const bool hasSceneOverlays = std::ranges::any_of(instances, [](const auto& instance)
        {
            return instance.Surface && instance.Surface->IsOpaqueSceneOverlay && HasDirectView(instance);
        });
        const bool samplesScene = std::ranges::any_of(instances, [](const auto& instance)
        {
            return instance.Surface && instance.Surface->SamplesOpaqueScene && !instance.Surface->IsOpaqueSceneOverlay &&
                HasDirectView(instance);
        });
        const auto extent = target.GetExtent();
        if (samplesScene || hasSceneOverlays)
        {
            if (m_opaqueExtent.Width != extent.Width || m_opaqueExtent.Height != extent.Height)
            {
                m_opaqueScene.reset();
                m_opaqueSceneBeforeOverlays.reset();
                m_opaqueExtent = extent;
            }
            const auto makeSnapshot = [&]()
            {
                auto snapshot = std::make_shared<RhiTexture>();
                snapshot->Initialize(device, RhiTextureDesc
                {
                    .Width = extent.Width,
                    .Height = extent.Height,
                    .Pixels = {},
                    .Format = RhiTextureFormat::Rgba16Float,
                    .RenderTarget = true,
                    .OptimizedClearColor = {0, 0, 0, 1},
                });
                return snapshot;
            };
            if (!m_opaqueScene)
            {
                m_opaqueScene = makeSnapshot();
            }
            if (samplesScene && hasSceneOverlays && !m_opaqueSceneBeforeOverlays)
            {
                m_opaqueSceneBeforeOverlays = makeSnapshot();
            }
            if (!m_copyOpaque)
            {
                auto copy = std::make_shared<RhiPipeline>();
                copy->Initialize(device, RhiPipelineDesc
                {
                    .VertexShader = std::as_bytes(std::span(shaders::kDeferredLightingVertex)),
                    .PixelShader = std::as_bytes(std::span(shaders::kCopyOpaquePixel)),
                    .SamplesTexture = true,
                    .WritesHdrSceneColor = true,
                    .VertexEntryPoint = "LightingVertex",
                    .PixelEntryPoint = "CopyOpaquePixel",
                });
                m_copyOpaque = std::move(copy);
            }
        }
        const auto& overlayInput = samplesScene ? m_opaqueSceneBeforeOverlays : m_opaqueScene;

        const auto& light = sourceLight;
        const float shadowConeScale = std::tan(settings.RayShadowAngularRadiusDegrees *
            (std::numbers::pi_v<float> / 180.0f));
        const bool adaptiveShadow = settings.Shadows == ShadowMethod::Adaptive16 && m_shadowRefinement;
        RayVisibilityQuality shadows;
        RayVisibilityQuality ambient;
        if (settings.Shadows >= ShadowMethod::RayTraced8)
        {
            shadows.RayCount = settings.Shadows == ShadowMethod::RayTraced8 ? 8u : 16u;
            shadows.HalfResolution = settings.Shadows == ShadowMethod::RayTraced16Upscaled ||
                settings.Shadows == ShadowMethod::Adaptive16;
        }
        else
        {
            shadows.HalfResolution = false;
        }
        if (settings.AmbientOcclusion >= AmbientOcclusionMethod::RayTraced8)
        {
            ambient.RayCount = settings.AmbientOcclusion == AmbientOcclusionMethod::RayTraced8 ? 8u : 16u;
            ambient.HalfResolution = settings.AmbientOcclusion == AmbientOcclusionMethod::RayTraced16Upscaled;
        }
        else
        {
            ambient.HalfResolution = false;
        }
        // Raster fallbacks always produce full-resolution outputs.
        if (m_effects[0] && !m_effects[0]->RequiresRayScene())
        {
            shadows.HalfResolution = false;
        }
        if (m_effects[1] && !m_effects[1]->RequiresRayScene())
        {
            ambient.HalfResolution = false;
        }
        const bool hasWorldCasters = std::ranges::any_of(instances, [](const auto& instance)
        {
            return !instance.IsCameraOnly && !IsTranslucent(instance);
        });
        const bool useRayTracing = std::ranges::any_of(m_effects, [](const auto& pass)
        {
            return pass && pass->RequiresRayScene();
        }) && std::ranges::any_of(instances, [](const auto& instance)
        {
            return instance.IsVisibleInRayTracing && !instance.IsCameraOnly && !IsTranslucent(instance) &&
                HasInvertibleScale(instance);
        });
        const bool faceShadows = LIBE_WITH_TOON_RENDERING && useRayTracing && m_effects[0] && m_effects[0]->RequiresRayScene() &&
            std::ranges::any_of(instances, [](const auto& instance)
            {
                return instance.IsVisibleInRayTracing && !instance.IsCameraOnly && instance.FaceShadowGroup != 0 &&
                    instance.Surface && instance.Surface->CastsFaceShadow &&
                    HasInvertibleScale(instance);
            });

        const auto& reflection = m_effects[LightingEffectIndex(RhiLightingEffect::Reflection)];
        const bool opaqueRayReflections = useRayTracing && reflection && reflection->RequiresRayScene();

        const auto& deviceInfo = device.GetInfo();
        const auto isRayTranslucent = [](const StaticMeshInstance& instance)
        {
            return instance.IsVisibleInRayTracing && IsTranslucent(instance) && !IsSurfaceOverlay(instance) &&
                !instance.Surface->IsOpaqueSceneOverlay &&
                HasDirectView(instance);
        };
        const auto isSecondaryRayTarget = [&](const StaticMeshInstance& instance)
        {
            return isRayTranslucent(instance) && !instance.IsCameraOnly &&
                (!instance.Surface->SamplesOpaqueScene || instance.Surface->HasSecondaryRayEntry);
        };
        const bool hasTransparency = std::ranges::any_of(instances, isRayTranslucent);
        bool rayTransparency = false;
        const char* transparencyPath = nullptr;
        std::size_t offsetCount = 0;
        if (hasTransparency)
        {
            if (settings.Transparency != TransparencyMethod::RayTraced)
            {
                transparencyPath = "raster (requested)";
            }
            else if (!deviceInfo.SupportsRayQuery && !deviceInfo.SupportsRayDispatch)
            {
                transparencyPath = "raster (no device ray tracing)";
            }
            else
            {
                for (const auto& instance : instances)
                {
                    if (!isRayTranslucent(instance))
                    {
                        continue;
                    }
                    if (!instance.VisibleInViews.empty())
                    {
                        transparencyPath = "raster (view-specific translucent visibility)";
                        break;
                    }
                    if (!HasInvertibleScale(instance))
                    {
                        transparencyPath = "raster (non-invertible translucent transform)";
                        break;
                    }
                    if (instance.Surface->VertexShader)
                    {
                        if (!instance.Surface->DeformationShader)
                        {
                            transparencyPath = "raster (missing vertex deformation compute shader)";
                            break;
                        }
                        if (offsetCount == m_offsetMeshes.size())
                        {
                            m_offsetMeshes.emplace_back();
                        }
                        if (!PrepareOffsetMesh(device, instance, m_offsetMeshes[offsetCount++]))
                        {
                            transparencyPath = "raster (vertex deformation pipeline unavailable)";
                            break;
                        }
                    }
                }
                if (!transparencyPath)
                {
                    rayTransparency = true;
                    transparencyPath = deviceInfo.SupportsRayQuery ?
                        (offsetCount != 0 ? "RT (camera query, vertex deformation)" : "RT (camera query)") :
                        (offsetCount != 0 ? "RT (camera dispatch, vertex deformation)" : "RT (camera dispatch)");
                }
            }
        }
        m_offsetMeshes.resize(offsetCount);
        if (transparencyPath != m_transparencyPath)
        {
            if (transparencyPath)
            {
                std::clog << "Translucency: " << transparencyPath << '\n';
            }
            m_transparencyPath = transparencyPath;
        }

        const bool rasterQueries = deviceInfo.SupportsRayQuery && deviceInfo.SupportsRaySurfaceConstants;
        const bool rayTransmission = rayTransparency && samplesScene && std::ranges::any_of(instances, [&](const auto& instance)
        {
            return isRayTranslucent(instance) && instance.Surface->SamplesOpaqueScene;
        });
        const bool usesRayColors = opaqueRayReflections || rayTransmission;
        if (usesRayColors)
        {
            PrepareRayColors(device, instances, rayTransmission ? decals : std::span<const ProjectedDecal>());
        }
        std::unordered_map<std::size_t, std::vector<RhiRayInstance::ProjectedDecal>> rayDecals;
        if (rayTransmission)
        {
            for (const auto& decal : decals)
            {
                check(decal.ReceiverIndex < instances.size());
                const auto& receiver = instances[decal.ReceiverIndex];
                const auto& tint = decal.Material.Tint.Values;
                if (!receiver.IsVisibleInRayTracing || receiver.DeformationSource || receiver.IsCameraOnly || IsTranslucent(receiver) ||
                    tint[3] <= 0.0f || !std::ranges::all_of(tint, [](float channel)
                    {
                        return std::isfinite(channel);
                    }))
                {
                    continue;
                }
                const auto region = m_rayColorRegions.find(decal.Material.Texture.get());
                if (decal.Material.Texture && region == m_rayColorRegions.end())
                {
                    continue;
                }

                RhiRayInstance::ProjectedDecal record
                {
                    .WorldToProjector = {},
                    .Tint = tint,
                    .Texture = decal.Material.Texture ? region->second.Texels : std::array<uint32_t, 3>(),
                };
                for (std::size_t axis = 0; axis < 3; ++axis)
                {
                    for (std::size_t row = 0; row < 4; ++row)
                    {
                        record.WorldToProjector[axis][row] = decal.WorldToProjector[row][axis];
                    }
                }
                rayDecals[decal.ReceiverIndex].push_back(record);
            }
        }
        const bool hasSecondaryTargets = rayTransparency && std::ranges::any_of(instances, isSecondaryRayTarget);
        const bool hasReflectionTargets = opaqueRayReflections || hasSecondaryTargets;
        const bool traceReflections = samplesScene && settings.Reflections == ReflectionMethod::RayTraced &&
            hasReflectionTargets && (rayTransparency || rasterQueries);
        if (samplesScene)
        {
            const char* path = settings.Reflections == ReflectionMethod::None ? "disabled" :
                settings.Reflections == ReflectionMethod::Ssr ? "SSR (requested)" :
                !deviceInfo.SupportsRayQuery && !deviceInfo.SupportsRayDispatch ? "SSR (no device ray tracing)" :
                !hasReflectionTargets ? "SSR (no traceable geometry)" :
                rayTransparency ? (deviceInfo.SupportsRayQuery ? "RT (camera query)" : "RT (camera dispatch)") :
                !deviceInfo.SupportsRayQuery ? "SSR (raster receiver requires inline ray queries)" :
                !rasterQueries ? "SSR (insufficient push constants for raster receiver)" : "RT (raster receiver)";
            if (path != m_translucentReflectionPath)
            {
                std::clog << "Translucent reflection: " << path << '\n';
                m_translucentReflectionPath = path;
            }
        }

        std::vector<EffectGeometry> geometry;
        geometry.reserve(instances.size());
        std::vector<MeshDraw> draws;
        draws.reserve(instances.size());
        std::vector<TranslucentDraw> surfaceOverlays;
        std::vector<TranslucentDraw> opaqueSceneOverlays;
        std::vector<TranslucentDraw> translucentDraws;
        std::vector<RayOverlayGroup> rayOverlays;
#if LIBE_WITH_TOON_RENDERING
        const auto& outline = settings.ToonOutline;
        const bool scaleOutline = outline.Method == ToonOutlineMethod::GBuffer &&
            outline.WidthMode == ToonOutlineWidthMode::ScreenSize;
        std::vector<ToonOutlineBounds> outlineBounds(scaleOutline ? instances.size() : 0);
#endif
        const std::array<RhiRaySurfaceRow, 1> defaultColor
        {
            RhiRaySurfaceRow{kDefaultMeshColor[0], kDefaultMeshColor[1], kDefaultMeshColor[2], 1.0f},
        };
        const uint32_t defaultMaterial = target.AddSurfaceMaterial({0.5f}, defaultColor);
        const auto addMaterial = [&](const StaticMeshSurface& surface)
        {
            return target.AddSurfaceMaterial({surface.Reflectance.Roughness, surface.Reflectance.Metallic}, surface.Values);
        };
        // RT records store material offsets. Append raster-only materials last so pooled
        // effects cannot shift those offsets. Keep draw order and receiver indices intact.
        m_rayMaterialRows.clear();
        if ((useRayTracing || rayTransparency) && std::ranges::any_of(instances, [](const auto& instance)
            {
                return !instance.IsVisibleInRayTracing && instance.Surface;
            }))
        {
            for (const auto& instance : instances)
            {
                if (instance.IsVisibleInRayTracing && instance.Surface)
                {
                    m_rayMaterialRows.push_back(addMaterial(*instance.Surface));
                }
            }
        }
        std::size_t rayMaterialIndex = 0;
        static const auto noPosePalette = std::make_shared<const Matrix4x4f>(Matrix4x4f::Identity());
        std::size_t offsetIndex = 0;
        for (std::size_t instanceIndex = 0; instanceIndex < instances.size(); ++instanceIndex)
        {
            const auto& instance = instances[instanceIndex];
            auto& mesh = GetMesh(device, instance);
            const bool partial = instance.Dynamic && deviceInfo.SupportsDynamicMeshUpdates;
            if (partial)
            {
                RecordVertexUpdates(target, mesh.Pipeline, *instance.Dynamic);
            }
            const auto& pose = instance.Deformation;
            const auto* surface = instance.Surface ? &*instance.Surface : nullptr;
            uint32_t materialRow = defaultMaterial;
            if (surface)
            {
                materialRow = instance.IsVisibleInRayTracing && !m_rayMaterialRows.empty() ?
                    m_rayMaterialRows[rayMaterialIndex++] : addMaterial(*surface);
            }
            const auto* offset = rayTransparency && isRayTranslucent(instance) && instance.Surface->VertexShader ?
                &m_offsetMeshes[offsetIndex++] : nullptr;
            if (offset)
            {
                target.AddSkinning(RhiSkinningJob
                {
                    .Geometry = offset->Pipeline,
                    .PaletteOwner = pose ? std::shared_ptr<const void>(pose) : noPosePalette,
                    .Palette = pose ? std::as_bytes(std::span(pose->Palette)) :
                        std::as_bytes(std::span(noPosePalette.get(), 1)),
                    .Revision = offset->Revision,
                    .MaterialRow = materialRow,
                    .HasPose = static_cast<bool>(pose),
                });
            }
            else if (pose)
            {
                target.AddSkinning(RhiSkinningJob
                {
                    .Geometry = mesh.Pipeline,
                    .PaletteOwner = pose,
                    .Palette = std::as_bytes(std::span(pose->Palette)),
                    .Revision = pose->Revision,
                });
            }
            const auto localToWorld = instance.WorldMatrix ? *instance.WorldMatrix : instance.Transform.GetMatrix();
            const auto normalToWorld = instance.WorldMatrix ? std::optional(GetNormalToWorld(localToWorld)) : std::nullopt;
            const bool translucent = IsTranslucent(instance);
            const bool overlay = IsSurfaceOverlay(instance);
            const bool opaqueSceneOverlay = surface && surface->IsOpaqueSceneOverlay;
            const auto* colorTexture = surface && surface->SamplesBaseColorTexture ? surface->BaseColorTexture.get() : nullptr;
            const auto colorRegion = usesRayColors && colorTexture ? m_rayColorRegions.find(colorTexture) : m_rayColorRegions.end();
            const bool hasRayColor = colorRegion != m_rayColorRegions.end();
            const bool tracesOverlay = usesRayColors && (!colorTexture || hasRayColor);
            const bool tracesInstance = isRayTranslucent(instance) ? rayTransparency :
                (!instance.IsCameraOnly && (overlay ? tracesOverlay : (!translucent && (useRayTracing || rayTransmission))));
            if (instance.IsVisibleInRayTracing && tracesInstance && HasInvertibleScale(instance))
            {
                const bool castsFaceShadow = faceShadows && !translucent && surface && surface->CastsFaceShadow &&
                    instance.FaceShadowGroup != 0;
                const uint8_t mask = translucent ? (kRhiTranslucentRayMask |
                    (isSecondaryRayTarget(instance) ? kRhiSecondaryTranslucentRayMask : 0u)) :
                    (castsFaceShadow ? kRhiOpaqueRayMask | kRhiFaceShadowRayMask : kRhiOpaqueRayMask);
                RhiRayInstance ray
                {
                    .Geometry = offset ? offset->Pipeline : mesh.Pipeline,
                    .Transform = {},
                    .VertexNormals = offset ? nullptr : mesh.VertexNormals,
                    .NormalToWorld = {},
                    .MaterialRow = materialRow,
                    .SurfaceInfo =
                    {
                        surface ? static_cast<float>(surface->RayId) : 0.0f,
                        surface ? surface->Reflectance.Roughness : 0.5f,
                        surface ? surface->Reflectance.Metallic : 0.0f,
                        castsFaceShadow ? static_cast<float>(instance.FaceShadowGroup) : 0.0f,
                    },
                    .SkinRevision = partial ? instance.Dynamic->Revision : offset ? offset->Revision : (pose ? pose->Revision : 0),
                    .SkinVertexCount = partial || offset || pose ? mesh.VertexCount : 0,
                    .Mask = overlay ? kRhiSurfaceOverlayRayMask : mask,
                    .VertexUvs = surface && (translucent || usesRayColors) ? mesh.VertexUvs : nullptr,
                };
                const auto textureRegion = hasRayColor ? colorRegion->second.Texels : std::array<uint32_t, 3>();

                if (normalToWorld)
                {
                    for (std::size_t row = 0; row < 3; ++row)
                    {
                        for (std::size_t axis = 0; axis < 3; ++axis)
                        {
                            ray.NormalToWorld[row][axis] = (*normalToWorld)[axis][row];
                        }
                    }
                }
                else
                {
                    const auto& scales = instance.Transform.Scale.Values;
                    const float minScale = std::min({std::abs(scales[0]), std::abs(scales[1]), std::abs(scales[2])});
                    const auto rotation = instance.Transform.Rotation.Normalized();
                    for (std::size_t axis = 0; axis < 3; ++axis)
                    {
                        Vector3f basis;
                        basis[axis] = minScale / scales[axis];
                        const auto column = rotation.RotateVector(basis);
                        for (std::size_t row = 0; row < 3; ++row)
                        {
                            ray.NormalToWorld[row][axis] = column[row];
                        }
                    }
                }
                for (std::size_t row = 0; row < 3; ++row)
                {
                    for (std::size_t column = 0; column < 4; ++column)
                    {
                        ray.Transform[row * 4 + column] = localToWorld[column][row];
                    }
                }
                if (overlay)
                {
                    // Separately animated components can still draw the same posed triangles.
                    // Keep their material order while recording a single ray intersection.
                    auto group = std::ranges::find_if(rayOverlays, [&](const RayOverlayGroup& candidate)
                    {
                        return candidate.Source->Mesh == instance.Mesh && candidate.Ray.Transform == ray.Transform &&
                            HasSameSkinPose(*candidate.Source, instance);
                    });
                    if (group == rayOverlays.end())
                    {
                        rayOverlays.push_back(RayOverlayGroup
                        {
                            .Source = &instance,
                            .Ray = std::move(ray),
                        });
                        group = std::prev(rayOverlays.end());
                    }
                    group->Ray.OverlayLayers.push_back(RhiRayOverlayLayer
                    {
                        .ShaderId = surface->RayId,
                        .MaterialRow = materialRow,
                        .BaseColorTexture = textureRegion,
                    });
                }
                else
                {
                    ray.BaseColorTexture = textureRegion;
                    if (const auto found = rayDecals.find(instanceIndex); found != rayDecals.end())
                    {
                        ray.ProjectedDecals = std::move(found->second);
                    }
                    target.AddRayInstance(ray);
                }
            }

            if (translucent)
            {
                if ((overlay || opaqueSceneOverlay || !rayTransparency || !instance.IsVisibleInRayTracing) && HasDirectView(instance))
                {
                    const auto minimum = pose ? pose->Minimum : mesh.Minimum;
                    const auto maximum = pose ? pose->Maximum : mesh.Maximum;
                    const auto center = ((minimum + maximum) * 0.5f).Values;
                    const auto world = localToWorld.TransformVector(Vector4f(center[0], center[1], center[2], 1.0f));
                    const bool raySurface = traceReflections && rasterQueries && usesRayColors &&
                        surface->SamplesOpaqueScene && !opaqueSceneOverlay;
                    auto& rasterDraws = opaqueSceneOverlay ? opaqueSceneOverlays : (overlay ? surfaceOverlays : translucentDraws);
                    rasterDraws.push_back(TranslucentDraw
                    {
                        .Draw = MeshDraw
                        {
                            .Instance = instance,
                            .LocalToWorld = localToWorld,
                            .Transform = instance.Transform,
                            .Pipeline = GetSurfacePipeline(device, mesh, *surface, raySurface),
                            .VertexCount = mesh.VertexCount,
                            .Surface = surface,
                            .MaterialRow = materialRow,
                            .IsSelected = false,
                            .NormalToWorld = normalToWorld,
                            .SceneTexture = opaqueSceneOverlay ? overlayInput :
                                surface->SamplesOpaqueScene ? m_opaqueScene : nullptr,
                            .RayColors = raySurface ? m_rayColors : nullptr,
                        },
                        .Center = Vector3f(world[0], world[1], world[2]),
                    });
                }
                continue;
            }

#if LIBE_WITH_TOON_RENDERING
            const auto outlineGroup = instance.ToonOutlineGroup.value_or(instanceIndex);
            if (scaleOutline)
            {
                check(outlineGroup <= instanceIndex);
                auto& bounds = outlineBounds[outlineGroup];
                // Bind geometry keeps the size steady as hair, limbs and clothing animate.
                for (std::size_t axis = 0; axis < 3; ++axis)
                {
                    bounds.Minimum[axis] = std::min(bounds.Minimum[axis], mesh.Minimum[axis]);
                    bounds.Maximum[axis] = std::max(bounds.Maximum[axis], mesh.Maximum[axis]);
                }
            }
#endif
            geometry.push_back(EffectGeometry
            {
                .Pipeline = mesh.Pipeline,
                .Source = mesh.Source,
                .LocalToWorld = localToWorld,
                .VertexCount = mesh.VertexCount,
                .Minimum = pose ? pose->Minimum : mesh.Minimum,
                .Maximum = pose ? pose->Maximum : mesh.Maximum,
                .IsCameraOnly = instance.IsCameraOnly,
            });
            draws.push_back(MeshDraw
            {
                .Instance = instance,
                .LocalToWorld = localToWorld,
                .Transform = instance.Transform,
                .Pipeline = surface ? GetSurfacePipeline(device, mesh, *surface) : mesh.Pipeline,
                .VertexCount = mesh.VertexCount,
                .Surface = surface,
                .MaterialRow = materialRow,
                .IsSelected = instance.IsSelected,
#if LIBE_WITH_TOON_RENDERING
                .OutlineGroup = outlineGroup,
#endif
                .FaceShadowGroup = faceShadows ? instance.FaceShadowGroup : 0u,
                .NormalToWorld = normalToWorld,
            });
        }
        const detail::PreparationTimer commands(&RhiRenderPreparation::DrawCommandsMs);
        for (const auto& overlay : rayOverlays)
        {
            target.AddRayInstance(overlay.Ray);
        }

        std::vector<RhiDrawConstants> viewConstants;
        viewConstants.reserve(views.size());
#if LIBE_WITH_TOON_RENDERING
        std::vector<std::optional<uint32_t>> outlineSizes(outlineBounds.size());
#endif

        const bool usesShadow = hasWorldCasters && m_effects[0] && (!m_effects[0]->RequiresRayScene() || useRayTracing);
        for (std::size_t viewIndex = 0; viewIndex < views.size(); ++viewIndex)
        {
            const auto& view = views[viewIndex];
#if LIBE_WITH_TOON_RENDERING
            std::ranges::fill(outlineSizes, std::nullopt);
#endif
            for (const auto& draw : draws)
            {
                if (!IsVisibleInView(draw.Instance, viewIndex))
                {
                    continue;
                }
#if LIBE_WITH_TOON_RENDERING
                uint32_t outlineSizeDeficit = 0;
                if (scaleOutline)
                {
                    auto& size = outlineSizes[draw.OutlineGroup];
                    if (!size)
                    {
                        const auto& bounds = outlineBounds[draw.OutlineGroup];
                        size = GetToonOutlineSizeDeficit(bounds.Minimum, bounds.Maximum,
                            draw.LocalToWorld * view.WorldToClip, view.Viewport.Width, view.Viewport.Height);
                    }
                    outlineSizeDeficit = *size;
                }
                RecordGeometry(target, view, draw, outlineSizeDeficit);
#else
                RecordGeometry(target, view, draw);
#endif
            }

            RhiDrawConstants constants
            {
            };
            // Perspective view-projection inversion is ill-conditioned at large
            // camera distances. Avoid amplifying float cofactor cancellation
            // before the shader even reconstructs its depth sample.
            Matrix4x4<double> worldToClip;
            for (std::size_t row = 0; row < 4; ++row)
            {
                for (std::size_t column = 0; column < 4; ++column)
                {
                    worldToClip[row][column] = view.WorldToClip[row][column];
                }
            }
            const auto clipToWorld = worldToClip.Inverse();
            for (std::size_t row = 0; row < 4; ++row)
            {
                for (std::size_t column = 0; column < 4; ++column)
                {
                    constants[row * 4 + column] = static_cast<float>(clipToWorld[row][column]);
                }
            }

            std::copy_n(light.TowardLight.Values.begin(), 3, constants.begin() + 16);
            std::copy_n(light.Radiance.Values.begin(), 3, constants.begin() + 20);
            constants[24] = static_cast<float>(view.Viewport.X);
            constants[25] = static_cast<float>(view.Viewport.Y);
            constants[26] = static_cast<float>(view.Viewport.Width);
            constants[27] = static_cast<float>(view.Viewport.Height);
            check(shadows.RayCount == 16 || shadows.RayCount == 8 || shadows.RayCount == 4);
            check(ambient.RayCount == 16 || ambient.RayCount == 8 ||
                ambient.RayCount == 4);
            // Pack only at the shader boundary; the CPU settings remain explicit.
            constants[23] = static_cast<float>(shadows.RayCount | (shadows.HalfResolution ? 32u : 0u) |
                (ambient.RayCount << 6u) | (ambient.HalfResolution ? 2048u : 0u));
            std::ranges::copy(view.CameraPosition.Values, constants.begin() + 28);

            constants[19] = shadowConeScale;
            // Active bits make skipped outputs neutral and prevent stale-frame reads.
            constants[23] += static_cast<float>((usesShadow ? 4096u : 0u) |
                (m_effects[1] && (!m_effects[1]->RequiresRayScene() || useRayTracing) ? 8192u : 0u) |
                (m_effects[2] && (!m_effects[2]->RequiresRayScene() || useRayTracing) ? 16384u : 0u) |
                (adaptiveShadow && useRayTracing ? kAdaptiveShadowBit : 0u));
            viewConstants.push_back(constants);
        }
        const LightingEffectContext context
        {
            .Device = device,
            .Frame = target,
            .Geometry = geometry,
            .Views = views,
            .Light = light,
            .Shadows = shadows,
            .AmbientOcclusion = ambient,
            .Constants = viewConstants,
            .RayColors = usesRayColors ? m_rayColors : nullptr,
        };
        for (const auto& effect : m_effects)
        {
            if (!draws.empty() && effect && (effect != m_effects[0] || usesShadow) &&
                (!effect->RequiresRayScene() || useRayTracing))
            {
                effect->Record(context);
            }
        }
#if LIBE_WITH_TOON_RENDERING
        uint32_t outlineFlags = 0;
        if (outline.Method == ToonOutlineMethod::Legacy)
        {
            outlineFlags = kLegacyOutlineBit;
        }
        else if (outline.Method == ToonOutlineMethod::GBuffer)
        {
            const auto width = std::clamp(outline.WidthHalfPixels, ToonOutlineSettings::kMinWidthHalfPixels,
                ToonOutlineSettings::kMaxWidthHalfPixels);
            outlineFlags = width << kOutlineWidthShift;
        }
        const auto outlineColor = static_cast<float>(outline.ColorSrgb & 0xFFFFFFu);
#endif

        const bool hasSelection = std::ranges::any_of(draws, &MeshDraw::IsSelected);
        for (std::size_t index = 0; !draws.empty() && index < views.size(); ++index)
        {
            if (adaptiveShadow && useRayTracing)
            {
                target.Draw(RhiDrawCommand
                {
                    .Pipeline = m_shadowRefinement,
                    .Constants = viewConstants[index],
                    .ConstantCount = 32,
                    .VertexCount = 3,
                    .Viewport = views[index].Viewport,
                });
            }

            auto compositeConstants = viewConstants[index];
#if LIBE_WITH_TOON_RENDERING
            // Composite-only data. Ray dispatch uses camera W for its tile offset.
            compositeConstants[23] += static_cast<float>(outlineFlags);
            compositeConstants[31] = outlineColor;
#endif
            target.Draw(RhiDrawCommand
            {
                .Pipeline = adaptiveShadow && useRayTracing ? m_adaptiveLighting : m_lighting,
                .Constants = compositeConstants,
                .ConstantCount = 32,
                .VertexCount = 3,
                .Viewport = views[index].Viewport,
            });
            if (hasSelection && views[index].ShowsSelectionOutline)
            {
                const auto bounds = GetOutlineBounds(views[index], index, draws, geometry);
                if (bounds.IsEmpty())
                {
                    continue;
                }
                if (!m_selectionOutline)
                {
                    auto pipeline = std::make_shared<RhiPipeline>();
                    pipeline->Initialize(device, RhiPipelineDesc
                    {
                        .VertexShader = std::as_bytes(std::span(shaders::kDeferredLightingVertex)),
                        .PixelShader = std::as_bytes(std::span(shaders::kSelectionOutlinePixel)),
                        .SamplesGBuffer = true,
                        .VertexEntryPoint = "LightingVertex",
                        .PixelEntryPoint = "SelectionOutlinePixel",
                    });
                    m_selectionOutline = std::move(pipeline);
                }
                target.Draw(RhiDrawCommand
                {
                    .Pipeline = m_selectionOutline,
                    .Constants = viewConstants[index],
                    .ConstantCount = 28,
                    .VertexCount = 3,
                    .Viewport = bounds,
                    .ColorPass = RhiColorPass::Overlay,
                });
            }
        }

        const bool reflectionsEnabled = settings.Reflections != ReflectionMethod::None;
        if (!surfaceOverlays.empty())
        {
            RecordRasterTransparency(target, views, surfaceOverlays, viewConstants, false);
        }
        RecordProjectedDecals(device, target, views, instances, decals);
        const auto captureScene = [&](const std::shared_ptr<RhiTexture>& snapshot)
        {
            target.FinishOpaqueScene(snapshot);
            target.Draw(RhiDrawCommand
            {
                .Pipeline = m_copyOpaque,
                .Constants = {},
                .ConstantCount = 0,
                .VertexCount = 3,
                .Viewport = extent,
                .Texture = snapshot,
            });
        };
        if (!opaqueSceneOverlays.empty())
        {
            captureScene(overlayInput);
            RecordRasterTransparency(target, views, opaqueSceneOverlays, viewConstants, false);
        }
        if (samplesScene)
        {
            captureScene(m_opaqueScene);
        }
        if (rayTransparency)
        {
            PrepareTransparencyPipelines(device);
            // The generated ray catalog can reference the scene even if no visible mesh uses it this frame.
            const auto inputs = std::make_shared<RhiRayTransparencyInputs>(RhiRayTransparencyInputs
            {
                .SceneColor = samplesScene ? m_opaqueScene : GetBaseColorTexture(device, nullptr),
            });
            for (std::size_t index = 0; index < views.size(); ++index)
            {
                auto constants = viewConstants[index];
                constants[3] = views[index].DepthProjection[0];
                constants[7] = views[index].DepthProjection[1];
                constants[19] = traceReflections ? 2.0f : reflectionsEnabled ? 1.0f : 0.0f;
                const RhiDrawCommand rayDraw
                {
                    .Pipeline = m_rayTransparency,
                    .Constants = constants,
                    .ConstantCount = 32,
                    .VertexCount = 3,
                    .Viewport = views[index].Viewport,
                    .Texture = usesRayColors ? m_rayColors : GetBaseColorTexture(device, nullptr),
                    .RayTransparency = inputs,
                };
                target.Draw(rayDraw);
                target.Draw(RhiDrawCommand
                {
                    .Pipeline = m_transparencyComposite,
                    .Constants = {},
                    .ConstantCount = 0,
                    .VertexCount = 3,
                    .Viewport = rayDraw.Viewport,
                });
            }
        }
        // Excluded translucent effects still need a direct draw after the RT composite.
        if (!translucentDraws.empty())
        {
            RecordRasterTransparency(target, views, translucentDraws, viewConstants, reflectionsEnabled);
        }
    }

    void StaticMeshRenderer::PrepareTransparencyPipelines(RhiDevice& device)
    {
        if (m_rayTransparency)
        {
            return;
        }

        const auto vertex = std::as_bytes(std::span(shaders::kDeferredLightingVertex));
        RhiPipelineDesc desc
        {
            .VertexShader = vertex,
            .PixelShader = std::as_bytes(std::span(shaders::kRayTransparencyPixel)),
            .SamplesTexture = true,
            .SamplesGBuffer = true,
            .SamplesRayScene = true,
            .LightingEffect = RhiLightingEffect::Transparency,
            .VertexEntryPoint = "LightingVertex",
            .PixelEntryPoint = "RayTransparencyPixel",
        };
        if (!device.GetInfo().SupportsRayQuery)
        {
            desc.VertexShader = {};
            desc.PixelShader = {};
#if PLATFORM_MACOS || PLATFORM_IOS
            desc.RayTracingLibrary = std::as_bytes(std::span(shaders::kTransparencyCompute));
            desc.RayEntryPoint = "TransparencyCompute";
#else
            desc.RayTracingLibrary = std::as_bytes(std::span(shaders::kDeferredRayDispatch));
            desc.RayEntryPoint = "TransparencyRayGen";
#endif
        }

        auto ray = std::make_shared<RhiPipeline>();
        ray->Initialize(device, desc);
        auto composite = std::make_shared<RhiPipeline>();
        composite->Initialize(device, RhiPipelineDesc
        {
            .VertexShader = vertex,
            .PixelShader = std::as_bytes(std::span(shaders::kTransparencyCompositePixel)),
            .AlphaBlend = true,
            .ColorSource = RhiLightingEffect::Transparency,
            .WritesHdrSceneColor = true,
            .VertexEntryPoint = "LightingVertex",
            .PixelEntryPoint = "TransparencyCompositePixel",
        });
        m_rayTransparency = std::move(ray);
        m_transparencyComposite = std::move(composite);
    }

    void StaticMeshRenderer::PreparePipelines(RhiDevice& device, const RenderSettings& settings)
    {
        const auto methodsFor = [](const RenderSettings& value)
        {
            return std::array
            {
                value.Shadows == ShadowMethod::None ? LightingEffectMethod::Disabled :
                    value.Shadows == ShadowMethod::ShadowMap ? LightingEffectMethod::Raster : LightingEffectMethod::RayTraced,
                value.AmbientOcclusion == AmbientOcclusionMethod::None ? LightingEffectMethod::Disabled :
                    value.AmbientOcclusion == AmbientOcclusionMethod::Ssao ? LightingEffectMethod::Raster : LightingEffectMethod::RayTraced,
                value.Reflections == ReflectionMethod::None ? LightingEffectMethod::Disabled :
                    value.Reflections == ReflectionMethod::Ssr ? LightingEffectMethod::Raster : LightingEffectMethod::RayTraced,
            };
        };
        const auto methods = methodsFor(settings);
        const auto previous = methodsFor(m_settings.value_or(settings));
        decltype(m_effects) replacements;
        std::array<bool, kOpaqueLightingEffectCount> changed
        {
        };
        for (std::size_t index = 0; index < methods.size(); ++index)
        {
            changed[index] = !m_settings || previous[index] != methods[index];
            if (changed[index])
            {
                replacements[index] = CreateLightingEffectPass(device, static_cast<RhiLightingEffect>(index + 1), methods[index]);
            }
        }
        // Commit replacement resources only after every new pass initialized successfully.
        for (std::size_t index = 0; index < methods.size(); ++index)
        {
            if (changed[index])
            {
                m_effects[index] = std::move(replacements[index]);
            }
        }
        m_settings = settings;
#if PLATFORM_WINDOWS
        if (settings.Shadows == ShadowMethod::Adaptive16 && device.GetInfo().SupportsRayQuery && !m_shadowRefinement)
        {
            auto refinement = std::make_shared<RhiPipeline>();
            refinement->Initialize(device, RhiPipelineDesc
            {
                .VertexShader = std::as_bytes(std::span(shaders::kDeferredLightingVertex)),
                .PixelShader = std::as_bytes(std::span(shaders::kRayShadowRefinementPixel)),
                .SamplesGBuffer = true,
                .SamplesRayScene = true,
                .LightingEffect = RhiLightingEffect::ShadowRefinement,
                .SamplesVisibility = true,
                .VertexEntryPoint = "LightingVertex",
                .PixelEntryPoint = "RayShadowRefinementPixel",
            });
            auto composite = std::make_shared<RhiPipeline>();
            composite->Initialize(device, RhiPipelineDesc
            {
                .VertexShader = std::as_bytes(std::span(shaders::kDeferredLightingVertex)),
                .PixelShader = std::as_bytes(std::span(shaders::kAdaptiveCompositePixel)),
                .SamplesGBuffer = true,
                .SamplesVisibility = true,
                .SamplesReflections = true,
                .SamplesShadowRefinement = true,
                .WritesHdrSceneColor = true,
                .VertexEntryPoint = "LightingVertex",
                .PixelEntryPoint = "AdaptiveCompositePixel",
            });
            m_shadowRefinement = std::move(refinement);
            m_adaptiveLighting = std::move(composite);
        }
#endif
        if (!m_lighting)
        {
            auto pipeline = std::make_shared<RhiPipeline>();
            pipeline->Initialize(device, RhiPipelineDesc
            {
                .VertexShader = std::as_bytes(std::span(shaders::kDeferredLightingVertex)),
                .PixelShader = std::as_bytes(std::span(shaders::kDeferredCompositePixel)),
                .SamplesGBuffer = true,
                .SamplesVisibility = true,
                .SamplesReflections = true,
                .WritesHdrSceneColor = true,
                .VertexEntryPoint = "LightingVertex",
                .PixelEntryPoint = "CompositePixel",
            });
            m_lighting = std::move(pipeline);
        }
    }

    void StaticMeshRenderer::Shutdown() noexcept
    {
        m_meshes.clear();
        m_colorTextures.clear();
        m_decalTextures.clear();
        m_whiteTexture.reset();
        m_rayColorWidth = m_rayColorHeight = m_rayColorUsedRows = 0;
        m_rayColorRegions.clear();
        m_rayColors.reset();
        m_lighting.reset();
        m_adaptiveLighting.reset();
        m_shadowRefinement.reset();
        m_selectionOutline.reset();
        m_copyOpaque.reset();
        m_opaqueScene.reset();
        m_opaqueSceneBeforeOverlays.reset();
        m_rayTransparency.reset();
        m_transparencyComposite.reset();
        m_offsetMeshes.clear();
        m_rayMaterialRows.clear();
        m_settings.reset();
        m_translucentReflectionPath = nullptr;
        m_transparencyPath = nullptr;
        for (auto& effect : m_effects)
        {
            effect.reset();
        }
    }
}
