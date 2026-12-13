#include "SurfaceAssets.h"
#include "AssetRef.h"
#include "AssetRegistry.h"
#include "AssetYaml.h"
#include "BuildConfig.h"
#include "CookedAsset.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <fstream>
#include <stdexcept>

namespace libe
{
    namespace
    {
        uint64_t ParameterSchema(std::span<const SurfaceProperty> properties)
        {
            ArchiveSchemaBuilder builder("libe::SurfaceParameters");
            for (const auto& property : properties)
            {
                if (property.ComponentCount == 1)
                {
                    builder.Field<float>(property.Name);
                }
                else
                {
                    ArchiveSchemaBuilder color;
                    for (uint32_t channel = 0; channel < property.ComponentCount; ++channel)
                    {
                        color.Field<float>(std::to_string(channel));
                    }
                    builder.Field(property.Name, color.Build());
                }
            }
            return builder.Build().GetIdentity();
        }

        std::runtime_error AssetError(const std::filesystem::path& path, std::string_view reason)
        {
            const auto name = path.u8string();
            return std::runtime_error("Asset '" + std::string(name.begin(), name.end()) + "': " + std::string(reason));
        }

        class ShaderReader
        {
        public:
            explicit ShaderReader(const std::filesystem::path& path)
                : m_path(path), m_file(path, std::ios::binary)
            {
                if (!m_file)
                {
                    throw AssetError(path, "compiled Shader is missing. Build the target first.");
                }
            }

            void Read(void* buffer, std::size_t size)
            {
                if (!m_file.read(static_cast<char*>(buffer), static_cast<std::streamsize>(size)))
                {
                    throw AssetError(m_path, "truncated compiled Shader.");
                }
            }

            uint32_t Word()
            {
                std::array<uint8_t, 4> bytes;
                Read(bytes.data(), bytes.size());
                return uint32_t(bytes[0]) | (uint32_t(bytes[1]) << 8) |
                    (uint32_t(bytes[2]) << 16) | (uint32_t(bytes[3]) << 24);
            }

            std::string Text()
            {
                const auto size = Word();
                if (size < 1 || size > 256)
                {
                    throw AssetError(m_path, "invalid compiled Shader string length.");
                }
                std::string text(size, '\0');
                Read(text.data(), size);
                return text;
            }

            bool IsAtEnd()
            {
                return m_file.peek() == std::ifstream::traits_type::eof();
            }

        private:
            const std::filesystem::path& m_path;
            std::ifstream m_file;
        };

        std::string_view Scalar(const YamlNode& node)
        {
            if (node.Type != YamlKind::Scalar)
            {
                throw std::runtime_error("expected a scalar Material value.");
            }
            return node.Text;
        }

        std::span<const YamlNode> Mapping(const YamlNode& node)
        {
            if (node.Type != YamlKind::Mapping)
            {
                throw std::runtime_error("expected a Material mapping.");
            }
            return node.Children;
        }

        float ReadNumber(const YamlNode& node)
        {
            const auto text = Scalar(node);
            float value;
            if (!detail::TryParseYamlNumber(text, value) || !std::isfinite(value))
            {
                throw std::runtime_error("expected a finite Material property value.");
            }
            return value;
        }
    }

    Shader::Shader(std::string guid, std::string name, std::vector<SurfaceProperty> properties,
        std::vector<std::byte> pixelShader, bool isUnlit, uint32_t rayId, bool samplesBaseColorTexture, bool isTranslucent,
        bool castsFaceShadow, bool receivesFaceShadow, bool samplesOpaqueScene, std::vector<std::byte> vertexShader,
        std::vector<std::byte> deformationShader, bool isOpaqueSceneOverlay, bool hasExplicitVertexOffsetProperties,
        bool hasSecondaryRayEntry)
        : Asset(std::move(guid)), m_name(std::move(name)), m_properties(std::move(properties)),
        m_pixelShader(std::make_shared<const std::vector<std::byte>>(std::move(pixelShader))),
        m_vertexShader(vertexShader.empty() ? nullptr : std::make_shared<const std::vector<std::byte>>(std::move(vertexShader))),
        m_deformationShader(deformationShader.empty() ? nullptr :
            std::make_shared<const std::vector<std::byte>>(std::move(deformationShader))),
        m_isUnlit(isUnlit),
        m_samplesBaseColorTexture(samplesBaseColorTexture), m_isTranslucent(isTranslucent), m_samplesOpaqueScene(samplesOpaqueScene),
        m_hasSecondaryRayEntry(hasSecondaryRayEntry),
        m_isOpaqueSceneOverlay(isOpaqueSceneOverlay), m_castsFaceShadow(castsFaceShadow),
        m_receivesFaceShadow(receivesFaceShadow), m_hasExplicitVertexOffsetProperties(hasExplicitVertexOffsetProperties), m_rayId(rayId),
        m_parameterSchemaIdentity(ParameterSchema(m_properties))
    {
        const auto time = std::ranges::find(m_properties, true, &SurfaceProperty::UsesSceneTime);
        if (time != m_properties.end())
        {
            const auto scale = std::ranges::find(m_properties, true, &SurfaceProperty::IsSceneTimeScale);
            m_sceneTimeBinding = SurfaceSceneTimeBinding
            {
                .TimeSlot = static_cast<std::size_t>(time - m_properties.begin()),
                .ScaleSlot = scale == m_properties.end() ? std::nullopt
                    : std::optional(static_cast<std::size_t>(scale - m_properties.begin())),
            };
        }
    }

    uint64_t Shader::GetParameterSchemaIdentity() const noexcept
    {
        return m_parameterSchemaIdentity;
    }

    uint32_t Shader::GetRayId() const noexcept
    {
        return m_rayId;
    }

    bool Shader::IsUnlit() const noexcept
    {
        return m_isUnlit;
    }

    bool Shader::SamplesBaseColorTexture() const noexcept
    {
        return m_samplesBaseColorTexture;
    }

    bool Shader::SamplesOpaqueScene() const noexcept
    {
        return m_samplesOpaqueScene;
    }

    bool Shader::HasSecondaryRayEntry() const noexcept
    {
        return m_hasSecondaryRayEntry;
    }

    bool Shader::IsOpaqueSceneOverlay() const noexcept
    {
        return m_isOpaqueSceneOverlay;
    }

    bool Shader::IsTranslucent() const noexcept
    {
        return m_isTranslucent;
    }

    bool Shader::CastsFaceShadow() const noexcept
    {
        return m_castsFaceShadow;
    }

    bool Shader::ReceivesFaceShadow() const noexcept
    {
        return m_receivesFaceShadow;
    }

    std::string_view Shader::GetName() const noexcept
    {
        return m_name;
    }

    std::span<const SurfaceProperty> Shader::GetProperties() const noexcept
    {
        return m_properties;
    }

    const std::optional<SurfaceSceneTimeBinding>& Shader::GetSceneTimeBinding() const noexcept
    {
        return m_sceneTimeBinding;
    }

    std::span<const std::byte> Shader::GetPixelShader() const noexcept
    {
        return *m_pixelShader;
    }

    const std::shared_ptr<const std::vector<std::byte>>& Shader::GetVertexShaderData() const noexcept
    {
        return m_vertexShader;
    }

    const std::shared_ptr<const std::vector<std::byte>>& Shader::GetDeformationShaderData() const noexcept
    {
        return m_deformationShader;
    }

    const std::shared_ptr<const std::vector<std::byte>>& Shader::GetPixelShaderData() const noexcept
    {
        return m_pixelShader;
    }

    bool Shader::HasExplicitVertexOffsetProperties() const noexcept
    {
        return m_hasExplicitVertexOffsetProperties;
    }

    void DescribeArchive(ArchiveSchemaBuilder& builder, std::type_identity<SharedPtr<Material>>)
    {
        detail::DescribeAssetReference(builder, "libe::SharedAsset", kMaterialAssetType);
    }

    void SerializeArchive(Archive& archive, SharedPtr<Material>& value)
    {
        std::string guid;
        if (archive.IsSaving() && value)
        {
            guid = value->GetGuid();
            if (!IsAssetGuid(guid))
            {
                throw std::runtime_error("A reflected Material pointer must reference an asset with a valid GUID.");
            }
        }
        detail::SerializeAssetReference(archive, GetArchiveSchema<SharedPtr<Material>>(), kMaterialAssetType, guid);
        if (archive.IsLoading())
        {
            if (guid.empty() || LIBE_SERVER)
            {
                value = nullptr;
                return;
            }
            const auto* assets = archive.FindReadContext<AssetRegistry>();
            if (!assets)
            {
                throw std::runtime_error("Restoring a Material pointer requires an asset registry.");
            }
            value = assets->LoadMaterial(guid);
        }
    }

    Material::Material(std::string guid, String name, SharedRef<Shader> shader, SurfacePropertyValues values,
        SurfaceReflectance reflectance, std::optional<std::array<float, 3>> reflectionTint,
        std::shared_ptr<const ColorTexture> baseColorTexture)
        : Asset(std::move(guid)), m_name(std::move(name)), m_shader(std::move(shader)),
        m_values(std::move(values)), m_reflectance(reflectance), m_baseColorTexture(std::move(baseColorTexture)),
        m_reflectionTint(reflectionTint.value_or(std::array{1.0f, 1.0f, 1.0f}))
    {
        m_values.resize(m_shader->GetProperties().size());
        if (!reflectionTint)
        {
            const auto properties = m_shader->GetProperties();
            const auto tint = std::ranges::find(properties, "Tint", &SurfaceProperty::Name);
            if (tint != properties.end() && tint->ComponentCount == 4)
            {
                const auto& color = m_values[static_cast<std::size_t>(tint - properties.begin())];
                for (std::size_t channel = 0; channel < m_reflectionTint.size(); ++channel)
                {
                    m_reflectionTint[channel] = std::clamp(color[channel], 0.0f, 1.0f);
                }
            }
        }

        if (!(reflectance.Roughness >= 0.0f && reflectance.Roughness <= 1.0f &&
            reflectance.Metallic >= 0.0f && reflectance.Metallic <= 1.0f) ||
            !std::ranges::all_of(m_reflectionTint, [](float channel)
            {
                return std::isfinite(channel) && channel >= 0.0f;
            }))
        {
            throw std::invalid_argument("Material requires normalized reflectance and finite, nonnegative reflection tint.");
        }
    }

    const String& Material::GetName() const noexcept
    {
        return m_name;
    }

    const SharedRef<Shader>& Material::GetShader() const noexcept
    {
        return m_shader;
    }

    const SurfacePropertyValues& Material::GetValues() const noexcept
    {
        return m_values;
    }

    const std::shared_ptr<const ColorTexture>& Material::GetBaseColorTexture() const noexcept
    {
        return m_baseColorTexture;
    }

    SurfaceReflectance Material::GetReflectance() const noexcept
    {
        return m_reflectance;
    }

    const std::array<float, 3>& Material::GetReflectionTint() const noexcept
    {
        return m_reflectionTint;
    }

    void Material::SetSurface(SharedRef<Shader> shader, SurfacePropertyValues values, SurfaceReflectance reflectance)
    {
        if (!(reflectance.Roughness >= 0.0f && reflectance.Roughness <= 1.0f &&
            reflectance.Metallic >= 0.0f && reflectance.Metallic <= 1.0f))
        {
            throw std::invalid_argument("Material reflectance must be in [0, 1].");
        }
        const auto properties = shader->GetProperties();
        values.resize(properties.size());
        for (std::size_t index = 0; index < properties.size(); ++index)
        {
            for (uint32_t channel = 0; channel < properties[index].ComponentCount; ++channel)
            {
                if (!std::isfinite(values[index][channel]))
                {
                    throw std::invalid_argument("Material properties must be finite.");
                }
            }
        }

        m_shader = std::move(shader);
        m_values = std::move(values);
        m_reflectance = reflectance;
    }

    SharedRef<Shader> LoadCompiledSurfaceShader(const std::filesystem::path& path, std::string guid)
    {
        ShaderReader reader(path);
        constexpr uint32_t kFormat = 0x3453464c;
        if (reader.Word() != kFormat)
        {
            throw AssetError(path, "unknown compiled Shader format.");
        }
        const auto rayId = reader.Word();
        const auto flags = reader.Word();
        constexpr uint32_t kSamplesOpaqueScene = 32u;
        constexpr uint32_t kVertexOffset = 64u;
        constexpr uint32_t kDeformation = 128u;
        constexpr uint32_t kOpaqueSceneOverlay = 256u;
        constexpr uint32_t kSecondaryRayEntry = 1u << 30;
        constexpr uint32_t kExplicitVertexProperties = 1u << 31;
        const auto previewTimeProperty = (flags & ~(kExplicitVertexProperties | kSecondaryRayEntry)) >> 9;
        const bool hasExplicitVertexOffsetProperties = (flags & kExplicitVertexProperties) != 0;
        const bool hasSecondaryRayEntry = (flags & kSecondaryRayEntry) != 0;
        const bool isOpaqueSceneOverlay = (flags & kOpaqueSceneOverlay) != 0;
        if (((flags & (kSamplesOpaqueScene | kVertexOffset)) != 0 && (flags & 7u) != 5u) ||
            (((flags & kDeformation) != 0 || hasExplicitVertexOffsetProperties) && (flags & kVertexOffset) == 0) ||
            (hasSecondaryRayEntry && ((flags & 7u) != 5u || isOpaqueSceneOverlay)) ||
            (isOpaqueSceneOverlay && (flags & (kSamplesOpaqueScene | kDeformation)) != kSamplesOpaqueScene))
        {
            throw AssetError(path, "invalid compiled Shader flags.");
        }
        auto name = reader.Text();
        const auto count = reader.Word();
        if (count > kMaxSurfaceProperties || previewTimeProperty > count)
        {
            throw AssetError(path, "invalid compiled Shader property count or preview time property index.");
        }

        std::vector<SurfaceProperty> properties;
        properties.reserve(count);
        bool hasSceneTime = false;
        bool hasSceneTimeScale = false;
        for (uint32_t index = 0; index < count; ++index)
        {
            auto propertyName = reader.Text();
            const auto type = reader.Word();
            SurfaceProperty property
            {
                .Name = std::move(propertyName),
                .ComponentCount = type & 0xffu,
                .Default = {},
                .UsesAnimationPreviewTime = previewTimeProperty == index + 1,
                .IsColor = (type & 0x100u) != 0,
                .AffectsVertexOffset = (type & 0x200u) != 0,
                .UsesSceneTime = (type & 0x400u) != 0,
                .IsSceneTimeScale = (type & 0x800u) != 0,
            };
            const uint32_t timeBindings = static_cast<uint32_t>(property.UsesAnimationPreviewTime) +
                static_cast<uint32_t>(property.UsesSceneTime) + static_cast<uint32_t>(property.IsSceneTimeScale);
            if ((type & ~0xfffu) != 0 || property.ComponentCount < 1 || property.ComponentCount > 4 ||
                (property.IsColor && property.ComponentCount != 4) ||
                (property.AffectsVertexOffset && !hasExplicitVertexOffsetProperties) ||
                timeBindings > 1u || (timeBindings != 0u && property.ComponentCount != 1) ||
                (property.UsesSceneTime && hasSceneTime) || (property.IsSceneTimeScale && hasSceneTimeScale) ||
                std::ranges::find(properties, property.Name, &SurfaceProperty::Name) != properties.end())
            {
                throw AssetError(path, "invalid compiled Shader property.");
            }
            hasSceneTime |= property.UsesSceneTime;
            hasSceneTimeScale |= property.IsSceneTimeScale;
            for (uint32_t channel = 0; channel < property.ComponentCount; ++channel)
            {
                const float value = std::bit_cast<float>(reader.Word());
                if (!std::isfinite(value))
                {
                    throw AssetError(path, "invalid compiled Shader property default.");
                }
                property.Default[channel] = value;
            }
            properties.push_back(std::move(property));
        }
        if (hasSceneTimeScale && !hasSceneTime)
        {
            throw AssetError(path, "compiled Shader has a scene time scale without a scene time property.");
        }

        const auto readStage = [&]()
        {
            const auto size = reader.Word();
            if (size < 1 || size > 16 * 1024 * 1024)
            {
                throw AssetError(path, "invalid compiled Shader bytecode length.");
            }
            std::vector<std::byte> bytecode(size);
            reader.Read(bytecode.data(), bytecode.size());
            return bytecode;
        };
        auto pixel = readStage();
        auto vertex = (flags & kVertexOffset) != 0 ? readStage() : std::vector<std::byte>();
        auto deformation = (flags & kDeformation) != 0 ? readStage() : std::vector<std::byte>();
        if (!reader.IsAtEnd())
        {
            throw AssetError(path, "unexpected trailing compiled Shader data.");
        }
        return MakeShared<Shader>(std::move(guid), std::move(name), std::move(properties), std::move(pixel), (flags & 1u) != 0,
            rayId, (flags & 2u) != 0, (flags & 4u) != 0, (flags & 8u) != 0, (flags & 16u) != 0,
            (flags & kSamplesOpaqueScene) != 0, std::move(vertex), std::move(deformation), isOpaqueSceneOverlay,
            hasExplicitVertexOffsetProperties, hasSecondaryRayEntry);
    }

    SharedRef<Material> LoadSurfaceMaterial(const std::filesystem::path& path, std::string guid,
        const AssetRegistry& registry)
    {
        try
        {
            std::ifstream file(path, std::ios::binary | std::ios::ate);
            const auto size = file.tellg();
            if (size < 1 || size > 64 * 1024)
            {
                throw std::runtime_error("invalid Material document size.");
            }
            std::string contents(static_cast<std::size_t>(size), '\0');
            file.seekg(0);
            if (!file.read(contents.data(), static_cast<std::streamsize>(size)))
            {
                throw std::runtime_error("could not read Material.");
            }

            const bool variable = contents.starts_with("LMT4");
            const bool hasTexture = contents.starts_with("LMT3");
            if (variable || hasTexture || contents.starts_with("LMT2"))
            {
                CookedAssetReader input(contents, variable ? "LMT4" : hasTexture ? "LMT3" : "LMT2",
                    CookedWireIdentity(variable ? kVariableMaterialWire : hasTexture ? kTexturedMaterialWire : kMaterialWire));
                const auto shaderGuid = input.Reference();
                const auto shader = registry.LoadShader(shaderGuid);
                const auto layout = input.Value<uint64_t>();
                if (layout != shader->GetParameterSchemaIdentity())
                {
                    throw std::runtime_error("Cooked Material Shader parameter schema mismatch.");
                }
                const auto count = variable ? input.Value<uint32_t>() : 2u;
                if (variable ? count != shader->GetProperties().size() : shader->GetProperties().size() > count)
                {
                    throw std::runtime_error("Cooked Material property count mismatch.");
                }
                SurfacePropertyValues values(count);
                for (auto& slot : values)
                {
                    for (auto& channel : slot)
                    {
                        channel = input.Value<float>();
                    }
                }
                const SurfaceReflectance reflectance
                {
                    .Roughness = input.Value<float>(),
                    .Metallic = input.Value<float>(),
                };
                const auto hasTint = input.Value<bool>();
                const std::array tint
                {
                    input.Value<float>(), input.Value<float>(), input.Value<float>(),
                };
                const auto textureGuid = hasTexture || variable ? input.Reference() : std::string();
                input.Finish();
                auto texture = hasTexture ? registry.LoadColorTexture(textureGuid) : nullptr;
                return MakeShared<Material>(std::move(guid), String(path.stem().u16string()), shader, values,
                    reflectance, hasTint ? std::optional(tint) : std::nullopt, std::move(texture));
            }
            const auto document = ParseAssetDocument(contents);
            std::map<std::string_view, const YamlNode*> fields;
            const auto entries = Mapping(document);
            for (std::size_t entry = 0; entry < entries.size(); entry += 2)
            {
                const auto key = Scalar(entries[entry]);
                if ((key != "version" && key != "shader" && key != "properties" &&
                    key != "roughness" && key != "metallic" && key != "reflectionTint" && key != "baseColorTexture") ||
                    !fields.emplace(key, &entries[entry + 1]).second)
                {
                    throw std::runtime_error("unknown or duplicate Material field.");
                }
            }
            if (!fields.contains("version") || Scalar(*fields.at("version")) != "1" || !fields.contains("shader"))
            {
                throw std::runtime_error("expected a version 1 Material and a Shader GUID.");
            }

            auto shader = registry.LoadShader(Scalar(*fields.at("shader")));
            const auto properties = shader->GetProperties();
            SurfacePropertyValues values(properties.size());
            for (std::size_t index = 0; index < properties.size(); ++index)
            {
                values[index] = properties[index].Default;
            }
            if (const auto overrides = fields.find("properties"); overrides != fields.end())
            {
                std::vector<bool> seen(properties.size());
                const auto parameters = Mapping(*overrides->second);
                for (std::size_t entry = 0; entry < parameters.size(); entry += 2)
                {
                    const auto key = Scalar(parameters[entry]);
                    const auto property = std::ranges::find(properties, key, &SurfaceProperty::Name);
                    if (property == properties.end())
                    {
                        throw std::runtime_error("unknown Material property '" + std::string(key) + "'.");
                    }
                    const auto index = static_cast<std::size_t>(property - properties.begin());
                    if (seen[index])
                    {
                        throw std::runtime_error("duplicate Material property '" + std::string(key) + "'.");
                    }
                    seen[index] = true;
                    const auto& node = parameters[entry + 1];
                    if (property->ComponentCount == 1)
                    {
                        values[index][0] = ReadNumber(node);
                        continue;
                    }
                    if (node.Type != YamlKind::Sequence || node.Children.size() != property->ComponentCount)
                    {
                        throw std::runtime_error("invalid component count for Material property '" + std::string(key) + "'.");
                    }
                    for (std::size_t channel = 0; channel < property->ComponentCount; ++channel)
                    {
                        values[index][channel] = ReadNumber(node.Children[channel]);
                    }
                }
            }
            const auto roughness = fields.find("roughness");
            const auto metallic = fields.find("metallic");
            const SurfaceReflectance reflectance
            {
                .Roughness = roughness == fields.end() ? 1.0f : ReadNumber(*roughness->second),
                .Metallic = metallic == fields.end() ? 0.0f : ReadNumber(*metallic->second),
            };
            std::optional<std::array<float, 3>> reflectionTint;
            if (const auto tint = fields.find("reflectionTint"); tint != fields.end())
            {
                const auto& node = *tint->second;
                if (node.Type != YamlKind::Sequence || node.Children.size() != 3)
                {
                    throw std::runtime_error("expected three components for Material reflectionTint.");
                }
                reflectionTint = std::array
                {
                    ReadNumber(node.Children[0]), ReadNumber(node.Children[1]), ReadNumber(node.Children[2]),
                };
            }
            const auto texture = fields.find("baseColorTexture");
            auto baseColorTexture = texture == fields.end() ? nullptr : registry.LoadColorTexture(Scalar(*texture->second));
            return MakeShared<Material>(std::move(guid), String(path.stem().u16string()), std::move(shader), values,
                reflectance, reflectionTint, std::move(baseColorTexture));
        }
        catch (const std::invalid_argument& error)
        {
            throw AssetError(path, error.what());
        }
        catch (const std::runtime_error& error)
        {
            throw AssetError(path, error.what());
        }
    }
}
