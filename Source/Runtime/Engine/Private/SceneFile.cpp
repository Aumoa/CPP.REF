#include "SceneFile.h"
#include "Actor.h"
#include "AssetMetadata.h"
#include "AssetRegistry.h"
#include "CameraComponent.h"
#include "DirectionalLightComponent.h"
#include "MovementComponent.h"
#include "RotatorComponent.h"
#include "Scene.h"
#include "StaticMeshComponent.h"
#include "Type.h"
#include <fmt/format.h>
#include <fmt/ranges.h>
#include <yaml.h>
#include <array>
#include <charconv>
#include <cmath>
#include <fstream>
#include <map>
#include <new>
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

        struct YamlNode
        {
            yaml_event_type_t Type;
            std::string Text;
            std::vector<YamlNode> Children;
        };

        class YamlReader final
        {
        public:
            explicit YamlReader(std::string_view contents)
            {
                if (!yaml_parser_initialize(&m_parser))
                {
                    throw std::bad_alloc();
                }
                yaml_parser_set_encoding(&m_parser, YAML_UTF8_ENCODING);
                yaml_parser_set_input_string(&m_parser,
                    reinterpret_cast<const unsigned char*>(contents.data()), contents.size());
            }

            ~YamlReader()
            {
                yaml_event_delete(&m_event);
                yaml_parser_delete(&m_parser);
            }

            YamlReader(const YamlReader&) = delete;
            YamlReader& operator=(const YamlReader&) = delete;

            YamlNode Read()
            {
                Require(Next(), YAML_STREAM_START_EVENT);
                Require(Next(), YAML_DOCUMENT_START_EVENT);
                Next();
                auto root = ReadNode(0);
                Require(m_event.type, YAML_DOCUMENT_END_EVENT);
                Require(Next(), YAML_STREAM_END_EVENT);
                return root;
            }

        private:
            static void Require(yaml_event_type_t actual, yaml_event_type_t expected)
            {
                if (actual != expected)
                {
                    throw std::runtime_error("Expected exactly one complete scene YAML document.");
                }
            }

            yaml_event_type_t Next()
            {
                yaml_event_delete(&m_event);
                if (!yaml_parser_parse(&m_parser, &m_event))
                {
                    throw std::runtime_error(fmt::format("Invalid scene YAML at line {}.", m_parser.problem_mark.line + 1));
                }
                return m_event.type;
            }

            YamlNode ReadNode(unsigned depth)
            {
                constexpr unsigned kMaxDepth = 12;
                if (depth == kMaxDepth)
                {
                    throw std::runtime_error("Scene YAML is nested too deeply.");
                }

                YamlNode node
                {
                    .Type = m_event.type,
                    .Text = {},
                    .Children = {},
                };
                if (m_event.type == YAML_SCALAR_EVENT)
                {
                    const auto& scalar = m_event.data.scalar;
                    RequirePlainType(scalar.anchor, scalar.tag);
                    node.Text.assign(reinterpret_cast<const char*>(scalar.value), scalar.length);
                    Next();
                    return node;
                }

                yaml_event_type_t end;
                switch (m_event.type)
                {
                case YAML_MAPPING_START_EVENT:
                    RequirePlainType(m_event.data.mapping_start.anchor, m_event.data.mapping_start.tag);
                    end = YAML_MAPPING_END_EVENT;
                    break;
                case YAML_SEQUENCE_START_EVENT:
                    RequirePlainType(m_event.data.sequence_start.anchor, m_event.data.sequence_start.tag);
                    end = YAML_SEQUENCE_END_EVENT;
                    break;
                default:
                    throw std::runtime_error("Expected a scene value. YAML aliases are unsupported.");
                }

                Next();
                while (m_event.type != end)
                {
                    node.Children.push_back(ReadNode(depth + 1));
                }
                Next();
                return node;
            }

            static void RequirePlainType(const yaml_char_t* anchor, const yaml_char_t* tag)
            {
                if (anchor || tag)
                {
                    throw std::runtime_error("YAML anchors and tags are unsupported.");
                }
            }

            yaml_parser_t m_parser;
            yaml_event_t m_event{};
        };

        std::string_view Scalar(const YamlNode& node)
        {
            if (node.Type != YAML_SCALAR_EVENT)
            {
                throw std::runtime_error("Expected a scalar value.");
            }
            return node.Text;
        }

        std::span<const YamlNode> Sequence(const YamlNode& node)
        {
            if (node.Type != YAML_SEQUENCE_START_EVENT)
            {
                throw std::runtime_error("Expected a sequence.");
            }
            return node.Children;
        }

        class Record
        {
        public:
            Record(const YamlNode& node, std::size_t fieldCount) : m_fields(node.Children)
            {
                if (node.Type != YAML_MAPPING_START_EVENT || m_fields.size() != fieldCount * 2)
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
            const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), result);
            if (error != std::errc() || end != text.data() + text.size() || !std::isfinite(result))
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

        std::string FloatText(float value)
        {
            if (!std::isfinite(value))
            {
                throw std::runtime_error("Scene values must be finite.");
            }
            return fmt::format("{}", value);
        }

        struct ComponentLoadContext
        {
            const AssetRegistry& Assets;
            std::map<std::string, SharedPtr<StaticMeshAsset>, std::less<>> Meshes;
        };

        template<typename T>
        std::string WriteSettings(const T&)
        {
            return "{}";
        }

        std::string WriteSettings(const CameraComponent& component)
        {
            const auto& camera = component.GetCamera();
            (void)camera.GetProjectionMatrix(1.0f);
            return fmt::format("{{projection: {}, fov: {}, height: {}, near: {}, far: {}}}",
                camera.Projection == CameraProjection::Perspective ? "Perspective" : "Orthographic",
                FloatText(camera.VerticalFovRadians), FloatText(camera.OrthographicHeight),
                FloatText(camera.NearPlane), FloatText(camera.FarPlane));
        }

        std::string WriteSettings(const DirectionalLightComponent& component)
        {
            return fmt::format("{{color: {}, intensity: {}}}",
                VectorText(component.GetColor()), FloatText(component.GetIntensity()));
        }

        std::string WriteSettings(const StaticMeshComponent& component)
        {
            const auto mesh = component.GetMesh();
            if (!mesh)
            {
                return "{mesh: null}";
            }
            const auto& guid = mesh->GetGuid();
            if (!IsAssetGuid(guid))
            {
                throw std::runtime_error("The mesh has no valid asset GUID.");
            }
            return fmt::format("{{mesh: \"{}\"}}", guid);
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

        void ReadSettings(StaticMeshComponent& component, ComponentLoadContext& context, const YamlNode& node)
        {
            const Record settings(node, 1);
            const auto guid = Scalar(settings.Get("mesh"));
            if (guid == "null")
            {
                return;
            }

            auto mesh = context.Meshes.find(guid);
            if (mesh == context.Meshes.end())
            {
                mesh = context.Meshes.emplace(std::string(guid), context.Assets.LoadStaticMesh(guid)).first;
            }
            component.SetMesh(mesh->second);
        }

        struct ComponentCodec
        {
            std::string_view Name;
            const std::type_info& NativeType;
            std::string (*Write)(const Component&);
            void (*Read)(Actor&, bool, ComponentLoadContext&, const YamlNode&);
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
                    return WriteSettings(static_cast<const T&>(component));
                },
                .Read = [](Actor& owner, bool tick, ComponentLoadContext& context, const YamlNode& node)
                {
                    const auto component = owner.AddComponent<T>();
                    ReadSettings(*component, context, node);
                    component->SetTickEnabled(tick);
                },
            };
        }

        const auto kComponentCodecs = std::array
        {
            Codec<CameraComponent>("Camera"),
            Codec<DirectionalLightComponent>("DirectionalLight"),
            Codec<MovementComponent>("Movement"),
            Codec<RotatorComponent>("Rotator"),
            Codec<StaticMeshComponent>("StaticMesh"),
        };

        void ReadComponent(Actor& actor, ComponentLoadContext& context, const YamlNode& node)
        {
            const Record entry(node, 3);
            const auto name = Scalar(entry.Get("type"));
            for (const auto& codec : kComponentCodecs)
            {
                if (codec.Name == name)
                {
                    codec.Read(actor, Boolean(entry.Get("tick")), context, entry.Get("settings"));
                    return;
                }
            }
            throw std::runtime_error(fmt::format("Unsupported scene component '{}'.", name));
        }

        void ReadActor(Scene& scene, ComponentLoadContext& context, const YamlNode& node)
        {
            const Record entry(node, 7);
            const auto name = Scalar(entry.Get("name"));
            try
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
                const auto actor = scene.CreateActor();
                actor->SetName(ReadName(name));
                actor->SetActive(Boolean(entry.Get("active")));
                actor->SetTickEnabled(Boolean(entry.Get("tick")));
                actor->SetTransform(transform);
                for (const auto& component : Sequence(entry.Get("components")))
                {
                    ReadComponent(*actor, context, component);
                }
            }
            catch (const std::exception& error)
            {
                throw std::runtime_error(fmt::format("Actor '{}': {}", name, error.what()));
            }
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

    std::string SerializeScene(const Scene& scene)
    {
        std::string result = "version: 1\nactors:";
        bool hasActors = false;
        scene.ForEachActor([&](const Actor& actor)
        {
            const auto name = QuoteName(actor.GetName());
            try
            {
                if (typeid(actor) != typeid(Actor))
                {
                    throw std::runtime_error("Only the base Actor is supported by scene version 1.");
                }
                const auto& transform = actor.GetTransform();
                const auto& rotation = transform.Rotation;
                (void)rotation.Normalized();
                result += fmt::format("\n  - name: {}\n    active: {}\n    tick: {}\n"
                    "    position: {}\n    rotation: {}\n    scale: {}\n    components:",
                    name, actor.IsActive(), actor.IsTickEnabled(), VectorText(transform.Position),
                    FloatList(rotation.Imaginary[0], rotation.Imaginary[1], rotation.Imaginary[2], rotation.W),
                    VectorText(transform.Scale));

                bool hasComponents = false;
                actor.ForEachComponent([&](const Component& component)
                {
                    for (const auto& codec : kComponentCodecs)
                    {
                        if (codec.NativeType == typeid(component))
                        {
                            result += fmt::format("\n      - type: {}\n        tick: {}\n        settings: {}",
                                codec.Name, component.IsTickEnabled(), codec.Write(component));
                            hasComponents = true;
                            return;
                        }
                    }
                    const auto type = QuoteName(component.GetType()->GetFullName());
                    throw std::runtime_error(fmt::format("Unsupported scene component {}.", type));
                }, Actor::ComponentOrder::Attachment);
                if (!hasComponents)
                {
                    result += " []";
                }
                hasActors = true;
            }
            catch (const std::exception& error)
            {
                throw std::runtime_error(fmt::format("Actor {}: {}", name, error.what()));
            }
        });
        if (!hasActors)
        {
            result += " []";
        }
        result += '\n';
        if (result.size() > kMaxSceneBytes)
        {
            throw std::runtime_error("Scene exceeds the file size limit.");
        }
        return result;
    }

    std::string SaveScene(const fs::path& path, const Scene& scene)
    {
        if (path.extension() != ".libeasset")
        {
            throw std::runtime_error("Scene path must end in .libeasset.");
        }
        auto contents = SerializeScene(scene);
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

    SharedRef<Scene> LoadScene(const fs::path& path, const AssetRegistry& assets)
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

        const auto yaml = YamlReader(contents).Read();
        const Record root(yaml, 2);
        if (Scalar(root.Get("version")) != "1")
        {
            throw std::runtime_error("Unsupported scene version.");
        }

        const auto scene = MakeShared<Scene>();
        ComponentLoadContext context
        {
            .Assets = assets,
            .Meshes = {},
        };
        for (const auto& actor : Sequence(root.Get("actors")))
        {
            ReadActor(*scene, context, actor);
        }
        return scene;
    }
}
