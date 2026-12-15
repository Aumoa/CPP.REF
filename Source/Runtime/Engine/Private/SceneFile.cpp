#include "SceneFile.h"
#include "Actor.h"
#include "BuildConfig.h"
#include "AssetMetadata.h"
#include "AssetRegistry.h"
#include "AssetYaml.h"
#include "CameraComponent.h"
#include "DirectionalLightComponent.h"
#include "MovementComponent.h"
#include "Scene.h"
#include "SceneScriptProperties.h"
#include "ScriptActorFactory.h"
#include "StaticMeshComponent.h"
#include "SkeletalMeshComponent.h"
#include "Type.h"
#include "YamlSerializer.h"
#include "CookedAsset.h"
#include <fmt/format.h>
#include <fmt/ranges.h>
#include <array>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <random>
#include <span>
#include <stdexcept>
#include <typeinfo>
#include <vector>

namespace libe
{
    namespace
    {
        namespace fs = std::filesystem;

        constexpr std::size_t kMaxSceneBytes = 32 * 1024 * 1024;
        constexpr uint32_t kNoParent = std::numeric_limits<uint32_t>::max();
        constexpr std::string_view kHierarchySceneWire =
            "scene/5;actors[parent:u32;script:string;properties:LRA2;components[tag:u8;properties:LRA2;mesh:string;material:string;tag5:clip:string];scriptProperties:optional-LRA2]";
        constexpr std::string_view kNativeActorSceneWire =
            "scene/7;actors[parent:u32;script:string;module:string;type:string;properties:LRA2;components[tag:u8;tag255:{module:string;type:string;properties:LRA2};legacy:{properties:LRA2;mesh:string;material:string;tag5:clip:string}];scriptProperties:optional-LRA2]";
        constexpr std::string_view kReflectedSceneWire =
            "scene/6;actors[parent:u32;script:string;properties:LRA2;components[tag:u8;tag255:{module:string;type:string;properties:LRA2};legacy:{properties:LRA2;mesh:string;material:string;tag5:clip:string}];scriptProperties:optional-LRA2]";
        constexpr uint8_t kReflectedComponentTag = 255;

        std::string_view Scalar(const YamlNode& node)
        {
            if (node.Type != YamlKind::Scalar)
            {
                throw std::runtime_error("Expected a scalar value.");
            }
            return node.Text;
        }

        std::span<const YamlNode> Sequence(const YamlNode& node)
        {
            if (node.Type != YamlKind::Sequence)
            {
                throw std::runtime_error("Expected a sequence.");
            }
            return node.Children;
        }

        const YamlNode* OptionalField(const YamlNode& node, std::string_view name)
        {
            for (std::size_t index = 0; index + 1 < node.Children.size(); index += 2)
            {
                if (Scalar(node.Children[index]) == name)
                {
                    return &node.Children[index + 1];
                }
            }
            return nullptr;
        }

        std::string WriteProperties(const Object& object)
        {
            YamlWriter writer;
            // Serialize's shared save/load hook is non-const; saving must not mutate logical state.
            // Scene visitation retains this instance through the complete dispatch.
            const_cast<Object&>(object).Serialize(writer);
            return writer.GetSerializer().GetText();
        }

        void ReadProperties(Object& object, const YamlNode& node, const AssetRegistry& assets)
        {
            if (const auto* properties = OptionalField(node, "properties"))
            {
                YamlReader reader(*properties);
                reader.SetReadContext(&assets);
                object.Serialize(reader);
            }
        }

        class Record
        {
        public:
            Record(const YamlNode& node, std::size_t fieldCount) : m_fields(node.Children)
            {
                if (node.Type != YamlKind::Mapping || m_fields.size() != fieldCount * 2)
                {
                    throw std::runtime_error("Unexpected scene record fields.");
                }
            }

            const YamlNode& Get(std::string_view key) const
            {
                // Reading each expected key with an exact field count rejects duplicate/unknown keys.
                for (std::size_t index = 0; index < m_fields.size(); index += 2)
                {
                    if (Scalar(m_fields[index]) == key)
                    {
                        return m_fields[index + 1];
                    }
                }
                throw std::runtime_error(fmt::format("Missing scene field '{}'.", key));
            }

        private:
            std::span<const YamlNode> m_fields;
        };


        float Number(const YamlNode& node)
        {
            const auto text = Scalar(node);
            float result;
            if (!detail::TryParseYamlNumber(text, result) || !std::isfinite(result))
            {
                throw std::runtime_error("Expected a finite float.");
            }
            return result;
        }

        bool Boolean(const YamlNode& node)
        {
            const auto text = Scalar(node);
            if (text == "true")
            {
                return true;
            }
            if (text == "false")
            {
                return false;
            }
            throw std::runtime_error("Expected 'true' or 'false'.");
        }

        template<std::size_t Count>
        std::array<float, Count> ReadNumbers(const YamlNode& node)
        {
            const auto items = Sequence(node);
            if (items.size() != Count)
            {
                throw std::runtime_error("Unexpected number of vector components.");
            }

            std::array<float, Count> values;
            for (std::size_t index = 0; index < Count; ++index)
            {
                values[index] = Number(items[index]);
            }
            return values;
        }

        Vector3f ReadVector(const YamlNode& node)
        {
            const auto [x, y, z] = ReadNumbers<3>(node);
            return Vector3f(x, y, z);
        }

        String ReadName(std::string_view utf8)
        {
            // libyaml has already validated the UTF-8 scalar.
            std::u16string name;
            for (std::size_t index = 0; index < utf8.size();)
            {
                const auto first = static_cast<unsigned char>(utf8[index++]);
                const unsigned count = first < 0x80 ? 0 : first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
                auto scalar = static_cast<uint32_t>(count == 0 ? first : first & (0x7f >> (count + 1)));
                for (unsigned next = 0; next < count; ++next)
                {
                    scalar = (scalar << 6) | (static_cast<unsigned char>(utf8[index++]) & 0x3f);
                }

                if (scalar > 0xffff)
                {
                    scalar -= 0x10000;
                    name.push_back(static_cast<char16_t>(0xd800 + (scalar >> 10)));
                    scalar = 0xdc00 + (scalar & 0x3ff);
                }
                name.push_back(static_cast<char16_t>(scalar));
            }
            return String(name);
        }

        void AppendUtf8(std::string& text, uint32_t scalar)
        {
            if (scalar < 0x80)
            {
                text += static_cast<char>(scalar);
                return;
            }
            const auto count = scalar < 0x800 ? 2u : scalar < 0x10000 ? 3u : 4u;
            const auto shift = 6 * (count - 1);
            text += static_cast<char>((0xffu << (8 - count)) | (scalar >> shift));
            for (auto remaining = shift; remaining != 0;)
            {
                remaining -= 6;
                text += static_cast<char>(0x80 | ((scalar >> remaining) & 0x3f));
            }
        }

        std::string QuoteName(std::u16string_view name)
        {
            std::string quoted = "\"";
            for (std::size_t index = 0; index < name.size(); ++index)
            {
                uint32_t scalar = name[index];
                if (scalar >= 0xd800 && scalar <= 0xdbff)
                {
                    if (index + 1 == name.size() || name[index + 1] < 0xdc00 || name[index + 1] > 0xdfff)
                    {
                        throw std::runtime_error("Actor name contains an unpaired UTF-16 surrogate.");
                    }
                    scalar = 0x10000 + ((scalar - 0xd800) << 10) + (name[++index] - 0xdc00);
                }
                else if (scalar >= 0xdc00 && scalar <= 0xdfff)
                {
                    throw std::runtime_error("Actor name contains an unpaired UTF-16 surrogate.");
                }
                if (scalar < 32 || (scalar >= 127 && scalar < 160) ||
                    scalar == 0x2028 || scalar == 0x2029 || scalar == 0xfeff || scalar == 0xfffe || scalar == 0xffff)
                {
                    quoted += fmt::format("\\u{:04x}", scalar);
                }
                else
                {
                    if (scalar == '"' || scalar == '\\')
                    {
                        quoted += '\\';
                    }
                    AppendUtf8(quoted, scalar);
                }
            }
            return quoted + '"';
        }

        template<typename... Floats>
        std::string FloatList(Floats... values)
        {
            if (!(std::isfinite(values) && ...))
            {
                throw std::runtime_error("Scene values must be finite.");
            }
            std::array fields
            {
                values...,
            };
            return fmt::format("[{}]", fmt::join(fields, ", "));
        }

        std::string VectorText(const Vector3f& value)
        {
            return FloatList(value[0], value[1], value[2]);
        }

        struct ComponentLoadContext
        {
            const AssetRegistry& Assets;
            std::map<std::string, SharedPtr<StaticMesh>, std::less<>> Meshes;
            std::map<std::string, SharedPtr<Material>, std::less<>> Materials;
        };

        template<class MeshComponent>
        std::string WriteMeshSettings(const MeshComponent& component)
        {
            const auto mesh = component.GetMesh();
            const auto material = component.GetMaterial();
            const auto assetGuid = [](const Asset& asset)
            {
                const auto guid = asset.GetGuid();
                if (!IsAssetGuid(guid))
                {
                    throw std::runtime_error("A mesh component references an asset without a valid GUID.");
                }
                return fmt::format("\"{}\"", guid);
            };
            const auto meshGuid = mesh ? assetGuid(*mesh) : "null";
            auto settings = fmt::format("{{mesh: {}", meshGuid);
            if (material)
            {
                fmt::format_to(std::back_inserter(settings), ", material: {}", assetGuid(*material));
            }
            if constexpr (std::is_same_v<MeshComponent, SkeletalMeshComponent>)
            {
                if (const auto clip = component.GetClip())
                {
                    fmt::format_to(std::back_inserter(settings), ", clip: {}", assetGuid(*clip));
                }
            }
            settings += '}';
            return settings;
        }

        template<typename T>
        void ReadSettings(T&, ComponentLoadContext&, const YamlNode& node)
        {
            (void)Record(node, 0);
        }

        void ReadSettings(CameraComponent& component, ComponentLoadContext&, const YamlNode& node)
        {
            const Record settings(node, 5);
            const auto projection = Scalar(settings.Get("projection"));
            if (projection != "Perspective" && projection != "Orthographic")
            {
                throw std::runtime_error("Unknown camera projection.");
            }
            const Camera camera
            {
                .Projection = projection == "Perspective" ? CameraProjection::Perspective : CameraProjection::Orthographic,
                .VerticalFovRadians = Number(settings.Get("fov")),
                .OrthographicHeight = Number(settings.Get("height")),
                .NearPlane = Number(settings.Get("near")),
                .FarPlane = Number(settings.Get("far")),
            };
            (void)camera.GetProjectionMatrix(1.0f);
            component.GetCamera() = camera;
        }

        void ReadSettings(DirectionalLightComponent& component, ComponentLoadContext&, const YamlNode& node)
        {
            const Record settings(node, 2);
            component.SetColor(ReadVector(settings.Get("color")));
            component.SetIntensity(Number(settings.Get("intensity")));
        }

        template<class MeshComponent>
        void ReadMeshSettings(MeshComponent& component, ComponentLoadContext& context, const YamlNode& node)
        {
            const bool hasMaterial = OptionalField(node, "material") != nullptr;
            constexpr bool kSkeletal = std::is_same_v<MeshComponent, SkeletalMeshComponent>;
            const bool hasClip = kSkeletal && OptionalField(node, "clip") != nullptr;
            const Record settings(node, 1 + static_cast<std::size_t>(hasMaterial) + hasClip);
            const auto guid = Scalar(settings.Get("mesh"));
            if (guid != "null")
            {
                if constexpr (std::is_same_v<MeshComponent, StaticMeshComponent>)
                {
                    auto mesh = context.Meshes.find(guid);
                    if (mesh == context.Meshes.end())
                    {
                        mesh = context.Meshes.emplace(std::string(guid), context.Assets.LoadStaticMesh(guid)).first;
                    }
                    component.SetMesh(mesh->second);
                }
                else
                {
                    component.SetMesh(context.Assets.LoadSkeletalMesh(guid));
                }
            }
            if (hasMaterial)
            {
                const auto materialGuid = Scalar(settings.Get("material"));
                if (!LIBE_SERVER && materialGuid != "null")
                {
                    auto material = context.Materials.find(materialGuid);
                    if (material == context.Materials.end())
                    {
                        material = context.Materials.emplace(std::string(materialGuid),
                            context.Assets.LoadMaterial(materialGuid)).first;
                    }
                    component.SetMaterial(material->second);
                }
            }
            if constexpr (kSkeletal)
            {
                if (hasClip)
                {
                    const auto clipGuid = Scalar(settings.Get("clip"));
                    if (clipGuid != "null")
                    {
                        component.SetClip(context.Assets.LoadAnimationClip(clipGuid));
                    }
                }
            }
        }

        struct ComponentCodec
        {
            std::string_view Name;
            const std::type_info& NativeType;
            std::string (*Write)(const Component&);
            SharedRef<Component> (*Read)(Actor&, bool, bool, ComponentLoadContext&, const YamlNode&);
        };

        template<typename T>
        ComponentCodec Codec(std::string_view name)
        {
            return ComponentCodec
            {
                .Name = name,
                .NativeType = typeid(T),
                .Write = [](const Component& component)
                {
                    if constexpr (std::is_same_v<T, StaticMeshComponent> || std::is_same_v<T, SkeletalMeshComponent>)
                    {
                        return WriteMeshSettings(static_cast<const T&>(component));
                    }
                    else
                    {
                        if constexpr (std::is_same_v<T, CameraComponent>)
                        {
                            (void)static_cast<const T&>(component).GetCamera().GetProjectionMatrix(1.0f);
                        }
                        else
                        {
                            (void)component;
                        }
                        return std::string("{}");
                    }
                },
                .Read = [](Actor& owner, bool tick, bool generated, ComponentLoadContext& context, const YamlNode& node)
                {
                    const auto component = owner.AddComponent<T>();
                    if constexpr (std::is_same_v<T, StaticMeshComponent> || std::is_same_v<T, SkeletalMeshComponent>)
                    {
                        (void)generated;
                        ReadMeshSettings(*component, context, node);
                    }
                    else if (!generated)
                    {
                        ReadSettings(*component, context, node);
                    }
                    else
                    {
                        (void)Record(node, 0);
                    }
                    component->SetTickEnabled(tick);
                    return SharedRef<Component>(component);
                },
            };
        }

        const auto kComponentCodecs = std::array
        {
            Codec<CameraComponent>("Camera"),
            Codec<DirectionalLightComponent>("DirectionalLight"),
            Codec<MovementComponent>("Movement"),
            Codec<StaticMeshComponent>("StaticMesh"),
            Codec<SkeletalMeshComponent>("SkeletalMesh"),
        };

        const Type& FindSceneType(const String& module, const String& name, const Assembly* gameAssembly,
            bool (*accept)(const Type&), std::string_view kind)
        {
            const Assembly* selected = nullptr;
            if (gameAssembly && gameAssembly->GetName() == module)
            {
                selected = gameAssembly;
            }
            else
            {
                for (const auto* assembly : reflection::GetTargetAssemblies())
                {
                    if (assembly->GetName() == module)
                    {
                        selected = assembly;
                        break;
                    }
                }
            }
            if (selected)
            {
                for (const auto* type : selected->GetTypes())
                {
                    if (type->GetFullName() == name && accept(*type))
                    {
                        return *type;
                    }
                }
            }
            throw std::runtime_error(fmt::format("Unsupported scene {} {} from module {}.",
                kind, QuoteName(name), QuoteName(module)));
        }

        void ValidateComponentValues(Component& component)
        {
            if (auto* camera = dynamic_cast<CameraComponent*>(&component))
            {
                (void)camera->GetCamera().GetProjectionMatrix(1.0f);
            }
            if (auto* light = dynamic_cast<DirectionalLightComponent*>(&component))
            {
                light->SetColor(light->GetColor());
                light->SetIntensity(light->GetIntensity());
            }
        }

        void ReadComponent(Actor& actor, ComponentLoadContext& context, const YamlNode& node,
            bool permitsReflectedComponents, const Assembly* gameAssembly)
        {
            const Record entry(node, 3);
            const auto name = Scalar(entry.Get("type"));
            if (permitsReflectedComponents && OptionalField(node, "module"))
            {
                const auto& type = detail::FindSceneComponentType(ReadName(Scalar(entry.Get("module"))),
                    ReadName(name), gameAssembly);
                const auto component = actor.AddComponent(type);
                YamlReader values(entry.Get("properties"));
                values.SetReadContext(&context.Assets);
                component->Serialize(values);
                ValidateComponentValues(*component);
                return;
            }

            for (const auto& codec : kComponentCodecs)
            {
                if (codec.Name == name)
                {
                    const auto* tick = OptionalField(node, "tick");
                    const auto* properties = OptionalField(node, "properties");
                    if ((tick == nullptr) == (properties == nullptr))
                    {
                        throw std::runtime_error("Expected either legacy component tick or generated properties.");
                    }
                    const auto component = codec.Read(actor, tick ? Boolean(*tick) : false,
                        properties != nullptr, context, entry.Get("settings"));
                    ReadProperties(*component, node, context.Assets);
                    ValidateComponentValues(*component);
                    return;
                }
            }
            throw std::runtime_error(fmt::format("Unsupported scene component '{}'.", name));
        }

        SharedRef<Actor> ReadActor(Scene& scene, ComponentLoadContext& context, const YamlNode& node,
            ScriptActorFactory* factory, SceneScriptProperties& scriptProperties, bool permitsScriptProperties,
            bool hasParent, bool permitsReflectedComponents, bool permitsNativeActors, const Assembly* gameAssembly)
        {
            const bool scripted = OptionalField(node, "script") != nullptr;
            const bool native = OptionalField(node, "type") != nullptr || OptionalField(node, "module") != nullptr;
            const bool generated = OptionalField(node, "properties") != nullptr;
            const auto* scriptValues = OptionalField(node, "scriptProperties");
            const Record entry(node, (generated ? 2 : 7) + scripted + (scriptValues != nullptr) + hasParent + (native ? 2 : 0));
            const auto name = generated ? std::string_view("serialized actor") : Scalar(entry.Get("name"));
            try
            {
                const auto scriptType = scripted ? ReadName(Scalar(entry.Get("script"))) : String();
                if (scripted && scriptType.IsEmpty())
                {
                    throw std::runtime_error("Script actor type is empty.");
                }
                if (native && (!permitsNativeActors || !generated || scripted))
                {
                    throw std::runtime_error("Invalid reflected Actor record.");
                }
                const auto actor = native ? CreateSceneActor(FindSceneActorType(
                    ReadName(Scalar(entry.Get("module"))), ReadName(Scalar(entry.Get("type"))), gameAssembly)) :
                    ConstructSceneActor(scene, scriptType, factory);
                if (native)
                {
                    scene.AddActor(actor);
                }
                if (!generated)
                {
                    const auto [x, y, z, w] = ReadNumbers<4>(entry.Get("rotation"));
                    const Quaternionf rotation(x, y, z, w);
                    (void)rotation.Normalized();
                    const Transformf transform
                    {
                        .Position = ReadVector(entry.Get("position")),
                        .Rotation = rotation,
                        .Scale = ReadVector(entry.Get("scale")),
                    };
                    actor->SetName(ReadName(name));
                    actor->SetActive(Boolean(entry.Get("active")));
                    actor->SetTickEnabled(Boolean(entry.Get("tick")));
                    actor->SetTransform(transform);
                }
                ReadProperties(*actor, node, context.Assets);
                const auto& loaded = actor->GetTransform();
                (void)loaded.Rotation.Normalized();
                (void)VectorText(loaded.Position);
                (void)VectorText(loaded.Scale);
                for (const auto& component : Sequence(entry.Get("components")))
                {
                    ReadComponent(*actor, context, component, permitsReflectedComponents, gameAssembly);
                }
                if (scriptValues)
                {
                    if (!scripted || !permitsScriptProperties)
                    {
                        throw std::runtime_error("Unexpected Script Actor properties in the scene.");
                    }
                    scriptProperties.ReadYaml(*actor, *scriptValues);
                }
                return actor;
            }
            catch (const std::exception& error)
            {
                throw std::runtime_error(fmt::format("Actor '{}': {}", name, error.what()));
            }
        }

        uint32_t ReadParent(const YamlNode& node)
        {
            const auto text = Scalar(node);
            uint32_t index;
            const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), index);
            if (error != std::errc() || end != text.data() + text.size() || index == kNoParent)
            {
                throw std::runtime_error("Expected a zero-based scene parent index.");
            }
            return index;
        }

        void AttachParents(std::span<const SharedRef<Actor>> actors, std::span<const uint32_t> parents)
        {
            std::vector<std::size_t> childCounts(actors.size());
            std::vector<uint32_t> firstChild(actors.size(), kNoParent);
            std::vector<uint32_t> nextSibling(actors.size(), kNoParent);
            for (auto index = parents.size(); index != 0; --index)
            {
                const auto child = static_cast<uint32_t>(index - 1);
                const auto parent = parents[child];
                if (parent == kNoParent)
                {
                    continue;
                }
                if (parent >= actors.size())
                {
                    throw std::runtime_error("Scene parent index is out of range.");
                }
                ++childCounts[parent];
                nextSibling[child] = firstChild[parent];
                firstChild[parent] = child;
            }

            std::vector<std::size_t> leaves;
            leaves.reserve(actors.size());
            for (std::size_t index = 0; index < actors.size(); ++index)
            {
                if (childCounts[index] == 0)
                {
                    leaves.push_back(index);
                }
            }
            for (std::size_t index = 0; index < leaves.size(); ++index)
            {
                const auto parent = parents[leaves[index]];
                if (parent != kNoParent && --childCounts[parent] == 0)
                {
                    leaves.push_back(parent);
                }
            }
            if (leaves.size() != actors.size())
            {
                throw std::runtime_error("Scene actor hierarchy contains a cycle.");
            }

            // Link each sibling list in file order, before linking its parent to an ancestor.
            for (const auto parent : leaves)
            {
                for (auto child = firstChild[parent]; child != kNoParent; child = nextSibling[child])
                {
                    actors[child]->SetParent(actors[parent]);
                }
            }
        }

        SharedRef<Scene> ReadCookedScene(std::string_view contents, const AssetRegistry& assets,
            ScriptActorFactory* factory, const Assembly* gameAssembly)
        {
            const bool hasNativeActors = contents.starts_with("LSC7");
            const bool hasReflectedComponents = hasNativeActors || contents.starts_with("LSC6");
            const bool hasHierarchy = hasReflectedComponents || contents.starts_with("LSC5");
            const bool hasSkeletalMeshes = hasHierarchy || contents.starts_with("LSC4");
            const bool hasScriptPayloads = hasSkeletalMeshes || contents.starts_with("LSC3");
            CookedAssetReader input(contents, hasNativeActors ? "LSC7" : hasReflectedComponents ? "LSC6" :
                hasHierarchy ? "LSC5" : hasSkeletalMeshes ? "LSC4" : hasScriptPayloads ? "LSC3" : "LSC2",
                CookedWireIdentity(hasNativeActors ? kNativeActorSceneWire : hasReflectedComponents ? kReflectedSceneWire :
                    hasHierarchy ? kHierarchySceneWire : hasSkeletalMeshes ? kSkeletalSceneWire :
                    hasScriptPayloads ? kScriptSceneWire : kSceneWire));
            const auto result = MakeShared<Scene>();
            SceneScriptProperties scriptProperties(factory);
            const auto actors = input.Count(16);
            std::vector<SharedRef<Actor>> loadedActors;
            std::vector<uint32_t> parents;
            for (uint32_t index = 0; index < actors; ++index)
            {
                if (hasHierarchy)
                {
                    parents.push_back(input.Value<uint32_t>());
                }
                const auto script = input.Text();
                const auto module = hasNativeActors ? input.Text() : String();
                const auto name = hasNativeActors ? input.Text() : String();
                const bool native = !module.IsEmpty() || !name.IsEmpty();
                if (native && (!script.IsEmpty() || module.IsEmpty() || name.IsEmpty()))
                {
                    throw std::runtime_error("Invalid cooked native scene Actor.");
                }
                const auto actor = native ? CreateSceneActor(FindSceneActorType(module, name, gameAssembly)) :
                    ConstructSceneActor(*result, script, factory);
                if (native)
                {
                    result->AddActor(actor);
                }
                if (hasHierarchy)
                {
                    loadedActors.push_back(actor);
                }
                input.ObjectValues(*actor, assets);
                const auto& transform = actor->GetTransform();
                (void)transform.Rotation.Normalized();
                (void)VectorText(transform.Position);
                (void)VectorText(transform.Scale);
                const auto count = input.Count(17);
                for (uint32_t componentIndex = 0; componentIndex < count; ++componentIndex)
                {
                    const auto tag = input.Value<uint8_t>();
                    if (hasReflectedComponents && tag == kReflectedComponentTag)
                    {
                        const auto componentModule = input.Text();
                        const auto componentName = input.Text();
                        const auto component = actor->AddComponent(detail::FindSceneComponentType(
                            componentModule, componentName, gameAssembly));
                        input.ObjectValues(*component, assets);
                        ValidateComponentValues(*component);
                        continue;
                    }

                    SharedPtr<Component> component;
                    // Explicit wire tags; source/registry enumeration order never selects the type.
                    switch (tag)
                    {
                    case 0:
                        component = actor->AddComponent<CameraComponent>();
                        break;
                    case 1:
                        component = actor->AddComponent<DirectionalLightComponent>();
                        break;
                    case 2:
                        component = actor->AddComponent<MovementComponent>();
                        break;
                    case 4:
                        component = actor->AddComponent<StaticMeshComponent>();
                        break;
                    case 5:
                        if (!hasSkeletalMeshes)
                        {
                            throw std::runtime_error("Invalid skeletal mesh tag for this cooked scene version.");
                        }
                        component = actor->AddComponent<SkeletalMeshComponent>();
                        break;
                    default:
                        throw std::runtime_error("Unknown cooked component tag.");
                    }
                    input.ObjectValues(*component, assets);
                    const auto mesh = input.Reference();
                    const auto material = input.Reference();
                    if (auto* target = dynamic_cast<StaticMeshComponent*>(component.Get()))
                    {
                        if (!mesh.empty())
                        {
                            target->SetMesh(assets.LoadStaticMesh(mesh));
                        }
                        if (!LIBE_SERVER && !material.empty())
                        {
                            target->SetMaterial(assets.LoadMaterial(material));
                        }
                    }
                    else if (auto* skeletal = dynamic_cast<SkeletalMeshComponent*>(component.Get()))
                    {
                        const auto clip = input.Reference();
                        if (!mesh.empty())
                        {
                            skeletal->SetMesh(assets.LoadSkeletalMesh(mesh));
                        }
                        if (!LIBE_SERVER && !material.empty())
                        {
                            skeletal->SetMaterial(assets.LoadMaterial(material));
                        }
                        if (!clip.empty())
                        {
                            skeletal->SetClip(assets.LoadAnimationClip(clip));
                        }
                    }
                    else if (!mesh.empty() || !material.empty())
                    {
                        throw std::runtime_error("Unexpected references on cooked component.");
                    }
                    ValidateComponentValues(*component);
                }
                if (hasScriptPayloads)
                {
                    const auto bytes = input.Payload();
                    if (!bytes.empty())
                    {
                        scriptProperties.ReadCooked(*actor, bytes);
                    }
                }
            }
            input.Finish();
            if (hasHierarchy)
            {
                AttachParents(loadedActors, parents);
            }
            return result;
        }

        std::string NewGuid()
        {
            std::random_device random;
            std::uniform_int_distribution<uint32_t> word;
            const auto a = word(random);
            const auto b = word(random);
            const auto c = word(random);
            const auto d = word(random);
            return fmt::format("{:08x}-{:04x}-{:04x}-{:04x}-{:04x}{:08x}",
                a, b >> 16, (b & 0x0fff) | 0x4000, ((c >> 16) & 0x3fff) | 0x8000, c & 0xffff, d);
        }

        void WriteFile(const fs::path& path, std::string_view contents)
        {
            std::ofstream stream(path, std::ios::binary);
            stream.write(contents.data(), static_cast<std::streamsize>(contents.size()));
            stream.close();
            if (!stream)
            {
                throw std::runtime_error("Could not write temporary scene file.");
            }
        }
    }

    bool IsSceneValueComponentType(const Type& type)
    {
        const auto* base = Component::StaticType();
        return &type != base && base->IsAssignableFrom(type) && type.CanCreateInstance() &&
            !StaticMeshComponent::StaticType()->IsAssignableFrom(type) &&
            !SkeletalMeshComponent::StaticType()->IsAssignableFrom(type);
    }

    bool IsSceneActorType(const Type& type)
    {
        return &type != Actor::StaticType() && Actor::StaticType()->IsAssignableFrom(type) && type.CanCreateInstance();
    }

    const Type& FindSceneActorType(const String& module, const String& name, const Assembly* gameAssembly)
    {
        return FindSceneType(module, name, gameAssembly, IsSceneActorType, "Actor");
    }

    const Type& detail::FindSceneComponentType(const String& module, const String& name, const Assembly* gameAssembly)
    {
        return FindSceneType(module, name, gameAssembly, IsSceneValueComponentType, "component");
    }

    SharedRef<Actor> CreateSceneActor(const Type& type)
    {
        if (!IsSceneActorType(type))
        {
            throw std::invalid_argument("A scene Actor must be a constructible reflected Actor subclass.");
        }
        return static_pointer_cast<Actor>(type.CreateInstance());
    }

    void RestoreSceneActor(Actor& actor, const Actor& source, const AssetRegistry* assets)
    {
        const auto values = ParseAssetDocument(WriteProperties(source));
        YamlReader reader(values);
        reader.SetReadContext(assets);
        actor.Serialize(reader);
    }

    std::string SerializeScene(const Scene& scene, ScriptActorFactory* factory)
    {
        std::string result = "\nactors:";
        SceneScriptProperties scriptProperties(factory);
        bool hasScriptPayloads = false;
        bool hasActors = false;
        bool hasNativeActors = false;
        bool hasHierarchy = false;
        bool hasReflectedComponents = false;
        std::map<const Actor*, std::size_t> indices;
        // The existing scene formats reconstruct siblings in file order. Use each
        // parent's child order in its occupied slots, keeping roots in scene order.
        std::map<const Actor*, std::size_t> nextChild;
        std::map<const Actor*, const Actor*> fileActors;
        scene.ForEachActor([&](const Actor& actor)
        {
            const auto parent = actor.GetParent();
            const auto* fileActor = parent ? parent->GetChildren()[nextChild[parent.Get()]++].Lock().Get() : &actor;
            fileActors.emplace(&actor, fileActor);
            indices.emplace(fileActor, indices.size());
        });
        scene.ForEachActor([&](const Actor& slot)
        {
            const auto& actor = *fileActors.at(&slot);
            try
            {
                const auto* managedType = actor.GetManagedType();
                const auto* nativeType = actor.GetType();
                const bool native = managedType == nullptr && typeid(actor) != typeid(Actor);
                if (native && (!nativeType->IsExactNativeType(actor) || !IsSceneActorType(*nativeType)))
                {
                    throw std::runtime_error("Scene requires a constructible reflected native Actor.");
                }
                const auto& transform = actor.GetTransform();
                const auto& rotation = transform.Rotation;
                (void)rotation.Normalized();
                (void)VectorText(transform.Position);
                (void)VectorText(transform.Scale);
                result += "\n  - properties: " + WriteProperties(actor);
                if (const auto parent = actor.GetParent())
                {
                    result += fmt::format("\n    parent: {}", indices.at(parent.Get()));
                    hasHierarchy = true;
                }

                if (managedType != nullptr)
                {
                    if (!factory)
                    {
                        throw std::runtime_error("Saving a Script Actor requires a Script actor factory.");
                    }
                    result += fmt::format("\n    script: {}", QuoteName(managedType->GetQualifiedName()));
                    const auto scriptValues = scriptProperties.WriteYaml(const_cast<Actor&>(actor));
                    if (!scriptValues.empty())
                    {
                        result += "\n    scriptProperties: " + scriptValues;
                        hasScriptPayloads = true;
                    }
                }
                if (native)
                {
                    result += fmt::format("\n    type: {}\n    module: {}",
                        QuoteName(nativeType->GetFullName()), QuoteName(nativeType->GetAssembly()->GetName()));
                    hasNativeActors = true;
                }
                result += "\n    components:";

                bool hasComponents = false;
                actor.ForEachComponent([&](const Component& component)
                {
                    for (const auto& codec : kComponentCodecs)
                    {
                        if (codec.NativeType == typeid(component))
                        {
                            result += fmt::format("\n      - type: {}\n        settings: {}\n        properties: {}",
                                codec.Name, codec.Write(component), WriteProperties(component));
                            hasComponents = true;
                            return;
                        }
                    }
                    const auto* type = component.GetType();
                    if (!component.GetManagedType() && type->IsExactNativeType(component) && IsSceneValueComponentType(*type))
                    {
                        result += fmt::format("\n      - type: {}\n        module: {}\n        properties: {}",
                            QuoteName(type->GetFullName()), QuoteName(type->GetAssembly()->GetName()), WriteProperties(component));
                        hasReflectedComponents = true;
                        hasComponents = true;
                        return;
                    }

                    throw std::runtime_error(fmt::format("Unsupported scene component {}.", QuoteName(type->GetFullName())));
                }, Actor::ComponentOrder::Attachment);
                if (!hasComponents)
                {
                    result += " []";
                }
                hasActors = true;
            }
            catch (const std::exception& error)
            {
                throw std::runtime_error(fmt::format("Actor payload: {}", error.what()));
            }
        });
        if (!hasActors)
        {
            result += " []";
        }
        result.insert(0, hasNativeActors ? "version: 6" : hasReflectedComponents ? "version: 5" :
            hasHierarchy ? "version: 4" : hasScriptPayloads ? "version: 3" : "version: 2");
        result += '\n';
        if (result.size() > kMaxSceneBytes)
        {
            throw std::runtime_error("Scene exceeds the file size limit.");
        }
        return result;
    }

    std::string SaveScene(const fs::path& path, const Scene& scene, ScriptActorFactory* factory)
    {
        if (path.extension() != ".libeasset")
        {
            throw std::runtime_error("Scene path must end in .libeasset.");
        }
        auto contents = SerializeScene(scene, factory);
        const auto metadata = GetAssetMetadataPath(path);
        const auto sceneStatus = fs::symlink_status(path);
        const auto metadataStatus = fs::symlink_status(metadata);
        const bool hasScene = fs::exists(sceneStatus);
        const bool hasMetadata = fs::exists(metadataStatus);
        if (hasScene != hasMetadata || (hasScene &&
            (!fs::is_regular_file(sceneStatus) || !fs::is_regular_file(metadataStatus) ||
                LoadAssetMetadata(path).Type != kSceneAssetType)))
        {
            throw std::runtime_error("Destination is not a complete scene asset.");
        }

        const auto temporary = path.parent_path() / (".libesave-" + NewGuid());
        const auto payload = temporary / "payload";
        const auto companion = temporary / "metadata";
        if (!fs::create_directory(temporary))
        {
            throw std::runtime_error("Could not reserve a directory for saving the scene.");
        }

        bool installedMetadata = false;
        std::error_code ignored;
        try
        {
            WriteFile(payload, contents);
            if (!hasMetadata)
            {
                WriteFile(companion, fmt::format("version: 1\nguid: {}\ntype: Scene\n", NewGuid()));
                fs::rename(companion, metadata);
                installedMetadata = true;
            }
            fs::rename(payload, path);
        }
        catch (...)
        {
            if (installedMetadata)
            {
                fs::remove(metadata, ignored);
            }
            fs::remove(payload, ignored);
            fs::remove(companion, ignored);
            fs::remove(temporary, ignored);
            throw;
        }
        fs::remove(temporary, ignored);
        return contents;
    }

    SharedRef<Actor> ConstructSceneActor(Scene& scene, const String& scriptType, ScriptActorFactory* factory)
    {
        if (scriptType.IsEmpty())
        {
            return scene.CreateActor();
        }
        if (!factory)
        {
            throw std::runtime_error("This scene requires a Script actor constructor.");
        }

        const auto actor = factory->Construct(scriptType);
        scene.AddActor(actor);
        return actor;
    }

    SharedRef<Scene> LoadScene(const fs::path& path, const AssetRegistry& assets,
        ScriptActorFactory* factory, const Assembly* gameAssembly)
    {
        if (LoadAssetMetadata(path).Type != kSceneAssetType)
        {
            throw std::runtime_error("Asset is not a scene.");
        }
        const auto size = fs::file_size(path);
        if (size > kMaxSceneBytes)
        {
            throw std::runtime_error("Scene exceeds the file size limit.");
        }
        std::string contents(static_cast<std::size_t>(size), '\0');
        std::ifstream stream(path, std::ios::binary);
        if (!stream.read(contents.data(), static_cast<std::streamsize>(contents.size())) ||
            stream.peek() != std::char_traits<char>::eof() || stream.bad())
        {
            throw std::runtime_error("Could not read the complete scene.");
        }

        return detail::DeserializeScene(contents, assets, factory, gameAssembly);
    }

    SharedRef<Scene> detail::DeserializeScene(std::string_view contents, const AssetRegistry& assets,
        ScriptActorFactory* factory, const Assembly* gameAssembly)
    {
        if (contents.starts_with("LSC2") || contents.starts_with("LSC3") ||
            contents.starts_with("LSC4") || contents.starts_with("LSC5") || contents.starts_with("LSC6") ||
            contents.starts_with("LSC7"))
        {
            return ReadCookedScene(contents, assets, factory, gameAssembly);
        }
        const auto yaml = ParseAssetDocument(contents);
        const Record root(yaml, 2);
        const auto version = Scalar(root.Get("version"));
        const bool hasNativeActors = version == "6";
        const bool hasReflectedComponents = hasNativeActors || version == "5";
        const bool hasHierarchy = hasReflectedComponents || version == "4";
        if (version != "1" && version != "2" && version != "3" && !hasHierarchy)
        {
            throw std::runtime_error("Unsupported scene version.");
        }

        const auto scene = MakeShared<Scene>();
        SceneScriptProperties scriptProperties(factory);
        ComponentLoadContext context
        {
            .Assets = assets,
            .Meshes = {},
            .Materials = {},
        };
        std::vector<SharedRef<Actor>> loadedActors;
        std::vector<uint32_t> parents;
        for (const auto& actor : Sequence(root.Get("actors")))
        {
            const auto* parent = hasHierarchy ? OptionalField(actor, "parent") : nullptr;
            const auto loaded = ReadActor(*scene, context, actor, factory, scriptProperties,
                version == "3" || hasHierarchy, parent != nullptr, hasReflectedComponents, hasNativeActors, gameAssembly);
            if (hasHierarchy)
            {
                loadedActors.push_back(loaded);
                parents.push_back(parent ? ReadParent(*parent) : kNoParent);
            }
        }
        if (hasHierarchy)
        {
            AttachParents(loadedActors, parents);
        }
        return scene;
    }
}
