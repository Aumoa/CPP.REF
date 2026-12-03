#include "SkeletalAssetFile.h"
#include "AssetMetadata.h"
#include "AssetRegistry.h"
#include "MemoryArchive.h"
#include <cmath>
#include <fstream>
#include <stdexcept>
#include <utility>

namespace libe
{
    namespace
    {
        constexpr uint32_t kVersion = 1;
        constexpr uint32_t kTangentChannel = 1;
        constexpr uint32_t kColorChannel = 2;
        constexpr uint64_t kMaxFileBytes = 256 * 1024 * 1024;
        constexpr uint32_t kMaxTextBytes = 64 * 1024;

        std::vector<std::byte> ReadFile(const std::filesystem::path& path)
        {
            std::ifstream stream(path, std::ios::binary | std::ios::ate);
            const auto size = static_cast<std::streamoff>(stream.tellg());
            if (size <= 0 || static_cast<uint64_t>(size) > kMaxFileBytes)
            {
                throw std::runtime_error("Missing, empty or oversized skeletal asset.");
            }
            std::vector<std::byte> bytes(static_cast<std::size_t>(size));
            stream.seekg(0);
            if (!stream.read(reinterpret_cast<char*>(bytes.data()), size))
            {
                throw std::runtime_error("Could not read skeletal asset.");
            }
            return bytes;
        }

        class SkeletalAssetReader
        {
        public:
            SkeletalAssetReader(const std::filesystem::path& path, std::string_view magic)
                : m_bytes(ReadFile(path))
                , m_reader(m_bytes)
            {
                const std::string_view content(reinterpret_cast<const char*>(m_bytes.data()), m_bytes.size());
                if (!content.starts_with(magic))
                {
                    throw std::runtime_error("Unexpected skeletal asset type.");
                }
                std::array<std::byte, 8> header;
                m_reader.ReadBytes(header);
                if (Value<uint32_t>() != kVersion)
                {
                    throw std::runtime_error("Unsupported skeletal asset version.");
                }
            }

            template<class T>
            T Value()
            {
                T value;
                m_reader << value;
                return value;
            }

            float Number()
            {
                const auto value = Value<float>();
                if (!std::isfinite(value))
                {
                    throw std::runtime_error("Non-finite skeletal asset value.");
                }
                return value;
            }

            template<std::size_t Count>
            Vector<float, Count> VectorValue()
            {
                Vector<float, Count> result;
                for (auto& value : result.Values)
                {
                    value = Number();
                }
                return result;
            }

            std::u8string Text()
            {
                const auto size = Value<uint32_t>();
                if (size > kMaxTextBytes || size > Remaining())
                {
                    throw std::runtime_error("Invalid skeletal asset string size.");
                }
                std::u8string text(size, u8'\0');
                m_reader.ReadBytes(std::as_writable_bytes(std::span(text)));
                return text;
            }

            std::size_t Remaining() const
            {
                return m_reader.GetRemainingBytes().value();
            }

        private:
            std::vector<std::byte> m_bytes;
            MemoryReader m_reader;
        };

        template<std::size_t Size>
        std::vector<AnimationKey<Size>> ReadAnimationKeys(SkeletalAssetReader& reader, float duration)
        {
            const auto count = reader.Value<uint32_t>();
            constexpr std::size_t kKeyBytes = (1 + 3 * Size) * sizeof(float);
            if (count > reader.Remaining() / kKeyBytes)
            {
                throw std::runtime_error("Invalid animation key count.");
            }

            std::vector<AnimationKey<Size>> keys;
            keys.reserve(count);
            for (uint32_t index = 0; index < count; ++index)
            {
                const auto time = reader.Number();
                if (time < 0.0f || time > duration + 0.00001f || (!keys.empty() && time <= keys.back().Time))
                {
                    throw std::runtime_error("Invalid animation key time.");
                }
                keys.push_back(AnimationKey<Size>
                {
                    .Time = time,
                    .Value = reader.VectorValue<Size>(),
                    .InSlope = reader.VectorValue<Size>(),
                    .OutSlope = reader.VectorValue<Size>(),
                });
            }
            return keys;
        }

        template<class Read>
        auto ReadWithPath(const std::filesystem::path& path, Read read)
        {
            try
            {
                return read();
            }
            catch (const std::logic_error& error)
            {
                const auto text = path.u8string();
                throw std::runtime_error(std::string(text.begin(), text.end()) + ": " + error.what());
            }
            catch (const std::runtime_error& error)
            {
                const auto text = path.u8string();
                throw std::runtime_error(std::string(text.begin(), text.end()) + ": " + error.what());
            }
        }
    }

    SharedRef<Skeleton> ReadSkeleton(const std::filesystem::path& path, std::string_view guid)
    {
        return ReadWithPath(path, [&]
        {
            SkeletalAssetReader reader(path, "LIBESKEL");
            auto name = reader.Text();
            const auto count = reader.Value<uint32_t>();
            constexpr std::size_t kMinimumNodeBytes = 48;
            if (count == 0 || count > reader.Remaining() / kMinimumNodeBytes)
            {
                throw std::runtime_error("Invalid skeleton node count.");
            }
            std::vector<SkeletonNode> nodes;
            nodes.reserve(count);
            for (uint32_t index = 0; index < count; ++index)
            {
                const auto parent = reader.Value<int32_t>();
                auto nodeName = reader.Text();
                const auto position = reader.VectorValue<3>();
                const auto rotation = reader.VectorValue<4>();
                const auto scale = reader.VectorValue<3>();
                nodes.push_back(SkeletonNode
                {
                    .Parent = parent,
                    .Name = std::move(nodeName),
                    .LocalPose =
                    {
                        .Position = position,
                        .Rotation = Quaternionf(Vector3f(rotation[0], rotation[1], rotation[2]), rotation[3]),
                        .Scale = scale,
                    },
                });
            }
            if (reader.Remaining() != 0)
            {
                throw std::runtime_error("Trailing skeleton data.");
            }
            return MakeShared<Skeleton>(std::string(guid), std::move(name), std::move(nodes));
        });
    }

    SharedRef<SkeletalMesh> ReadSkeletalMesh(const std::filesystem::path& path, std::string_view guid,
        const AssetRegistry& assets)
    {
        return ReadWithPath(path, [&]
        {
            SkeletalAssetReader reader(path, "LIBESKIN");
            auto name = reader.Text();
            const auto reference = reader.Text();
            const std::string skeletonGuid(reference.begin(), reference.end());
            if (!IsAssetGuid(skeletonGuid))
            {
                throw std::runtime_error("Invalid skeleton GUID.");
            }

            SkeletalMeshData data
            {
                .MeshNode = reader.Value<uint32_t>(),
                .Geometry = {},
                .Tangents = {},
                .Influences = {},
                .Joints = {},
                .Sections = {},
            };
            const auto vertexCount = reader.Value<uint32_t>();
            const auto indexCount = reader.Value<uint32_t>();
            const auto sectionCount = reader.Value<uint32_t>();
            const auto jointCount = reader.Value<uint32_t>();
            const auto channels = reader.Value<uint32_t>();
            const bool hasTangents = (channels & kTangentChannel) != 0;
            const bool hasColors = (channels & kColorChannel) != 0;
            const uint64_t vertexBytes = 64 + (hasTangents ? 16 : 0) + (hasColors ? 4 : 0);
            if ((channels & ~(kTangentChannel | kColorChannel)) != 0 || vertexCount == 0 ||
                indexCount == 0 || indexCount % 3 != 0 || sectionCount == 0 || jointCount == 0 ||
                vertexCount * vertexBytes + 4ull * indexCount + 12ull * sectionCount + 68ull * jointCount != reader.Remaining())
            {
                throw std::runtime_error("Invalid skeletal mesh counts or channel layout.");
            }

            data.Joints.resize(jointCount);
            for (auto& joint : data.Joints)
            {
                joint.Node = reader.Value<uint32_t>();
                for (std::size_t row = 0; row < 4; ++row)
                {
                    joint.InverseBind[row] = reader.VectorValue<4>();
                }
            }
            uint32_t nextIndex = 0;
            data.Sections.resize(sectionCount);
            for (auto& section : data.Sections)
            {
                section = SkeletalMeshSection
                {
                    .FirstIndex = reader.Value<uint32_t>(),
                    .IndexCount = reader.Value<uint32_t>(),
                    .MaterialSlot = reader.Value<uint32_t>(),
                };
                if (section.FirstIndex != nextIndex || section.IndexCount > indexCount - nextIndex ||
                    section.IndexCount == 0 || section.IndexCount % 3 != 0)
                {
                    throw std::runtime_error("Invalid skeletal mesh section.");
                }
                nextIndex += section.IndexCount;
            }
            if (nextIndex != indexCount)
            {
                throw std::runtime_error("Skeletal mesh sections do not cover the index stream.");
            }

            auto& geometry = data.Geometry;
            geometry.Positions.resize(vertexCount);
            geometry.Normals.resize(vertexCount);
            geometry.Uv0.resize(vertexCount);
            geometry.Colors0.resize(hasColors ? vertexCount : 0);
            data.Tangents.resize(hasTangents ? vertexCount : 0);
            data.Influences.resize(vertexCount);
            for (uint32_t vertex = 0; vertex < vertexCount; ++vertex)
            {
                geometry.Positions[vertex] = reader.VectorValue<3>();
                geometry.Normals[vertex] = reader.VectorValue<3>();
                geometry.Uv0[vertex] = reader.VectorValue<2>();
                if (hasTangents)
                {
                    data.Tangents[vertex] = reader.VectorValue<4>();
                }
                if (hasColors)
                {
                    for (auto& channel : geometry.Colors0[vertex].Values)
                    {
                        channel = reader.Value<uint8_t>() / 255.0f;
                    }
                }
                auto& influences = data.Influences[vertex];
                for (auto& joint : influences.Joints)
                {
                    joint = reader.Value<uint32_t>();
                    if (joint >= jointCount)
                    {
                        throw std::runtime_error("Skeletal mesh vertex refers to an invalid joint.");
                    }
                }
                auto& weights = influences.Weights;
                weights = reader.VectorValue<4>();
                const auto sum = weights[0] + weights[1] + weights[2] + weights[3];
                if (weights[0] < 0.0f || weights[1] < 0.0f || weights[2] < 0.0f || weights[3] < 0.0f ||
                    std::abs(sum - 1.0f) > 0.0001f)
                {
                    throw std::runtime_error("Invalid normalized skeletal mesh weights.");
                }
            }
            geometry.Indices.resize(indexCount);
            for (auto& index : geometry.Indices)
            {
                index = reader.Value<uint32_t>();
                if (index >= vertexCount)
                {
                    throw std::runtime_error("Skeletal mesh index exceeds the vertex count.");
                }
            }
            return MakeShared<SkeletalMesh>(std::string(guid), std::move(name), assets.LoadSkeleton(skeletonGuid),
                std::move(data));
        });
    }

    SharedRef<AnimationClip> ReadAnimationClip(const std::filesystem::path& path, std::string_view guid,
        const AssetRegistry& assets)
    {
        return ReadWithPath(path, [&]
        {
            SkeletalAssetReader reader(path, "LIBEANIM");
            auto name = reader.Text();
            const auto reference = reader.Text();
            std::string skeletonGuid(reference.begin(), reference.end());
            const auto duration = reader.Number();
            const auto sampleRate = reader.Number();
            const auto loop = reader.Value<uint32_t>();
            const auto count = reader.Value<uint32_t>();
            constexpr std::size_t kMinimumTrackBytes = 16;
            if (!IsAssetGuid(skeletonGuid) || duration <= 0.0f || sampleRate <= 0.0f || loop > 1 ||
                count == 0 || count > reader.Remaining() / kMinimumTrackBytes)
            {
                throw std::runtime_error("Invalid animation clip header.");
            }

            const auto skeleton = assets.LoadSkeleton(skeletonGuid);
            const auto nodeCount = skeleton->GetNodes().size();
            if (count > nodeCount)
            {
                throw std::runtime_error("Animation track count exceeds the skeleton node count.");
            }

            std::vector<AnimationTrack> tracks;
            tracks.reserve(count);
            for (uint32_t index = 0; index < count; ++index)
            {
                const auto node = reader.Value<uint32_t>();
                if (node >= nodeCount || (!tracks.empty() && node <= tracks.back().Node))
                {
                    throw std::runtime_error("Invalid or unordered animation track node.");
                }
                auto track = AnimationTrack
                {
                    .Node = node,
                    .Positions = ReadAnimationKeys<3>(reader, duration),
                    .Rotations = ReadAnimationKeys<4>(reader, duration),
                    .Scales = ReadAnimationKeys<3>(reader, duration),
                };
                if (track.Positions.empty() && track.Rotations.empty() && track.Scales.empty())
                {
                    throw std::runtime_error("Empty animation track.");
                }
                tracks.push_back(std::move(track));
            }
            if (reader.Remaining() != 0)
            {
                throw std::runtime_error("Trailing animation clip data.");
            }
            return MakeShared<AnimationClip>(std::string(guid), std::move(name), std::move(skeletonGuid), duration,
                loop != 0, std::move(tracks));
        });
    }
}
