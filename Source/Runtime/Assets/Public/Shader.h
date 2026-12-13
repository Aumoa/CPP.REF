#pragma once

#include "Asset.h"
#include "NativeGameApi.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>
#include "Shader.generated.h"

namespace libe
{
    inline constexpr std::size_t kMaxSurfaceProperties = 1024;
    using SurfacePropertyValues = std::vector<std::array<float, 4>>;

    struct SurfaceProperty
    {
        std::string Name;
        uint32_t ComponentCount;
        std::array<float, 4> Default;
        bool UsesAnimationPreviewTime = false;
        bool IsColor = false;
        bool AffectsVertexOffset = false;
        bool UsesSceneTime = false;
        bool IsSceneTimeScale = false;
    };

    struct SurfaceSceneTimeBinding
    {
        std::size_t TimeSlot;
        std::optional<std::size_t> ScaleSlot;
    };

#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#pragma warning(push)
#pragma warning(disable: 4251 4275)
#endif
    LIBECLASS()
    class LIBE_GAME_API Shader final : public Asset
    {
        GENERATED_BODY()

    public:
        Shader(std::string guid, std::string name, std::vector<SurfaceProperty> properties, std::vector<std::byte> pixelShader, bool isUnlit = false,
            uint32_t rayId = 0, bool samplesBaseColorTexture = false, bool isTranslucent = false,
            bool castsFaceShadow = false, bool receivesFaceShadow = false, bool samplesOpaqueScene = false,
            std::vector<std::byte> vertexShader = {}, std::vector<std::byte> deformationShader = {}, bool isOpaqueSceneOverlay = false,
            bool hasExplicitVertexOffsetProperties = false, bool hasSecondaryRayEntry = false);

        uint32_t GetRayId() const noexcept;
        uint64_t GetParameterSchemaIdentity() const noexcept;
        bool IsUnlit() const noexcept;
        bool SamplesOpaqueScene() const noexcept;
        bool HasSecondaryRayEntry() const noexcept;
        bool IsOpaqueSceneOverlay() const noexcept;
        bool IsTranslucent() const noexcept;
        bool SamplesBaseColorTexture() const noexcept;
        bool CastsFaceShadow() const noexcept;
        bool ReceivesFaceShadow() const noexcept;
        std::string_view GetName() const noexcept;
        std::span<const SurfaceProperty> GetProperties() const noexcept;
        const std::optional<SurfaceSceneTimeBinding>& GetSceneTimeBinding() const noexcept;
        bool HasExplicitVertexOffsetProperties() const noexcept;
        std::span<const std::byte> GetPixelShader() const noexcept;
        const std::shared_ptr<const std::vector<std::byte>>& GetVertexShaderData() const noexcept;
        const std::shared_ptr<const std::vector<std::byte>>& GetDeformationShaderData() const noexcept;
        const std::shared_ptr<const std::vector<std::byte>>& GetPixelShaderData() const noexcept;

    private:
        std::string m_name;
        std::vector<SurfaceProperty> m_properties;
        std::optional<SurfaceSceneTimeBinding> m_sceneTimeBinding;
        std::shared_ptr<const std::vector<std::byte>> m_pixelShader;
        std::shared_ptr<const std::vector<std::byte>> m_vertexShader;
        std::shared_ptr<const std::vector<std::byte>> m_deformationShader;
        bool m_isUnlit;
        bool m_samplesBaseColorTexture;
        bool m_isTranslucent;
        bool m_samplesOpaqueScene;
        bool m_hasSecondaryRayEntry;
        bool m_isOpaqueSceneOverlay;
        bool m_castsFaceShadow;
        bool m_receivesFaceShadow;
        bool m_hasExplicitVertexOffsetProperties;
        uint32_t m_rayId;
        uint64_t m_parameterSchemaIdentity;
    };
#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#pragma warning(pop)
#endif
}
