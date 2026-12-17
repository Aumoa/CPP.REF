#pragma once

#include "DynamicMeshSurface.h"
#include "Matrix.h"
#include "Material.h"
#include "ProjectedDecalMaterial.h"
#include "Renderer.h"
#include "RenderSettings.h"
#include "RhiViewport.h"
#include "RhiPipeline.h"
#include "SkeletalMesh.h"
#include "Transform.h"
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace libe
{
    // The G-buffer stores a 15-bit face shadow group beside the first normal component.
    inline constexpr uint32_t kMaxFaceShadowGroup = 32767;

    class LightingEffectPass;
    class RhiDevice;
    class RhiFrame;

    struct DirectionalLight
    {
        Vector3f TowardLight;
        Vector3f Radiance;
    };

    struct StaticMeshView
    {
        RhiViewport Viewport;
        Matrix4x4f WorldToClip;
        Vector3f CameraPosition;
        bool ShowsSelectionOutline = false;
        // Device Z = (x * forwardDepth + y) / (perspective ? forwardDepth : 1).
        std::array<float, 3> DepthProjection{};
    };

    struct StaticMeshSurface
    {
        std::shared_ptr<const std::vector<std::byte>> PixelShader;
        std::shared_ptr<const std::vector<std::byte>> VertexShader = nullptr;
        std::shared_ptr<const std::vector<std::byte>> DeformationShader = nullptr;
        SurfacePropertyValues Values;
        SurfaceReflectance Reflectance;
        uint32_t RayId = 0;
        bool SamplesBaseColorTexture = false;
        std::shared_ptr<const ColorTexture> BaseColorTexture = nullptr;
        bool IsTranslucent = false;
        bool SamplesOpaqueScene = false;
        bool HasSecondaryRayEntry = false;
        bool IsOpaqueSceneOverlay = false;
        bool CastsFaceShadow = false;
        bool ReceivesFaceShadow = false;
        std::optional<SurfacePropertyValues> VertexOffsetValues = std::nullopt;
    };

    struct StaticMeshInstance
    {
        std::shared_ptr<const MeshGeometry> Mesh;
        Transformf Transform;
        std::optional<StaticMeshSurface> Surface;
        bool IsSelected = false;
        std::shared_ptr<const MeshDeformationSource> DeformationSource = nullptr;
        std::shared_ptr<const MeshDeformation> Deformation = nullptr;
        // Index of the first instance sharing this transform and outline size in the frame.
        std::optional<std::size_t> ToonOutlineGroup = std::nullopt;
        uint32_t FaceShadowGroup = 0;
        std::optional<Matrix4x4f> WorldMatrix = std::nullopt;
        // Indexed by the frame's view list. An empty list means visible in every view.
        std::vector<uint8_t> VisibleInViews = {};
        bool IsCameraOnly = false;
        bool IsVisibleInRayTracing = true;
        std::shared_ptr<const DynamicMeshSnapshot> Dynamic = nullptr;
    };

    struct ProjectedDecal
    {
        std::size_t ReceiverIndex;
        Matrix4x4f WorldToProjector;
        ProjectedDecalMaterial Material;
    };

    class StaticMeshRenderer final : public Renderer
    {
    public:
        StaticMeshRenderer();
        virtual ~StaticMeshRenderer() noexcept override;
        void RemoveExpiredMeshes();
        void Record(RhiDevice& device, RhiFrame& target, std::span<const StaticMeshView> views,
            std::span<const StaticMeshInstance> instances,
            const DirectionalLight& light, const RenderSettings& settings = RenderSettings(),
            std::span<const ProjectedDecal> decals = {});
        virtual void Shutdown() noexcept override;

    private:
        struct SurfacePipeline
        {
            std::weak_ptr<const std::vector<std::byte>> PixelShader;
            std::weak_ptr<const ColorTexture> Texture;
            std::shared_ptr<RhiPipeline> Pipeline;
            bool RaySurface = false;
        };

        struct MeshEntry
        {
            std::weak_ptr<const void> Source;
            std::shared_ptr<RhiPipeline> Pipeline;
            std::map<std::pair<const std::vector<std::byte>*, const ColorTexture*>, SurfacePipeline> Surfaces;
            std::shared_ptr<const std::vector<std::array<float, 4>>> VertexNormals;
            std::shared_ptr<const std::vector<std::array<float, 4>>> VertexUvs;
            uint32_t VertexCount;
            Vector3f Minimum;
            Vector3f Maximum;
            std::shared_ptr<RhiPipeline> ProjectedDecalPipeline = nullptr;
        };

        struct OffsetMesh
        {
            std::weak_ptr<const void> Source;
            std::weak_ptr<const std::vector<std::byte>> Shader;
            std::shared_ptr<RhiPipeline> Pipeline;
            SurfacePropertyValues Values = {};
            std::array<float, 2> Reflectance = {};
            uint64_t PoseRevision = 0;
            uint64_t Revision = 0;
        };

        void PreparePipelines(RhiDevice& device, const RenderSettings& settings);
        void PrepareTransparencyPipelines(RhiDevice& device);
        MeshEntry& GetMesh(RhiDevice& device, const StaticMeshInstance& instance);
        bool PrepareOffsetMesh(RhiDevice& device, const StaticMeshInstance& instance, OffsetMesh& offset);
        const std::shared_ptr<RhiPipeline>& GetSurfacePipeline(RhiDevice& device, MeshEntry& mesh,
            const StaticMeshSurface& surface, bool raySurface = false);
        std::shared_ptr<RhiTexture> GetBaseColorTexture(RhiDevice& device, const std::shared_ptr<const ColorTexture>& source);
        void PrepareRayColors(RhiDevice& device, std::span<const StaticMeshInstance> instances,
            std::span<const ProjectedDecal> decals);
        void RecordProjectedDecals(RhiDevice& device, RhiFrame& target, std::span<const StaticMeshView> views,
            std::span<const StaticMeshInstance> instances, std::span<const ProjectedDecal> decals);

        std::unordered_map<const void*, MeshEntry> m_meshes;
        std::vector<OffsetMesh> m_offsetMeshes;
        std::vector<uint32_t> m_rayMaterialRows;
        std::vector<RhiVertex> m_vertices;
        std::map<std::weak_ptr<const ColorTexture>, std::weak_ptr<RhiTexture>, std::owner_less<>> m_colorTextures;
        std::map<std::weak_ptr<const ColorTexture>, std::shared_ptr<RhiTexture>, std::owner_less<>> m_decalTextures;
        std::shared_ptr<RhiTexture> m_whiteTexture;
        struct RayColorRegion
        {
            std::weak_ptr<const ColorTexture> Source;
            std::array<uint32_t, 3> Texels;
        };

        std::unordered_map<const ColorTexture*, RayColorRegion> m_rayColorRegions;
        std::shared_ptr<RhiTexture> m_rayColors;
        uint32_t m_rayColorWidth = 0;
        uint32_t m_rayColorHeight = 0;
        uint32_t m_rayColorUsedRows = 0;
        std::shared_ptr<RhiPipeline> m_lighting;
        std::shared_ptr<RhiPipeline> m_adaptiveLighting;
        std::shared_ptr<RhiPipeline> m_shadowRefinement;
        std::shared_ptr<RhiPipeline> m_selectionOutline;
        std::shared_ptr<RhiTexture> m_opaqueScene;
        std::shared_ptr<RhiTexture> m_opaqueSceneBeforeOverlays;
        RhiViewport m_opaqueExtent;
        std::shared_ptr<RhiPipeline> m_copyOpaque;
        std::shared_ptr<RhiPipeline> m_rayTransparency;
        std::shared_ptr<RhiPipeline> m_transparencyComposite;
        std::array<std::unique_ptr<LightingEffectPass>, kOpaqueLightingEffectCount> m_effects;
        std::optional<RenderSettings> m_settings;
        const char* m_translucentReflectionPath = nullptr;
        const char* m_transparencyPath = nullptr;
    };
}
