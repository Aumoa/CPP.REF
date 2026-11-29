#include "StaticMeshFile.h"
#include "AssetMetadata.h"

#include <array>
#include <bit>
#include <cmath>
#include <fstream>
#include <limits>
#include <random>
#include <stdexcept>
#include <utility>

namespace libe
{
    namespace
    {
        // v1: LIBE, MESH, version, vertex count, index count, then eight float32
        // components per vertex (position, normal, UV) and uint32 indices.
        // v2 adds a channel mask, then writes contiguous position, normal, UV, color and index arrays.
        // Only present channels are written. All words are little endian.
        constexpr uint32_t kMagic = 0x4542494c;
        constexpr uint32_t kStaticMesh = 0x4853454d;
        constexpr uint32_t kLegacyVersion = 1;
        constexpr uint32_t kVersion = 2;
        constexpr uint32_t kNormalChannel = 1u << 0;
        constexpr uint32_t kUvChannel = 1u << 1;
        constexpr uint32_t kColorChannel = 1u << 2;
        constexpr uint32_t kKnownChannels = kNormalChannel | kUvChannel | kColorChannel;
        constexpr uint64_t kWordBytes = 4;
        constexpr uint64_t kLegacyHeaderBytes = 5 * kWordBytes;
        constexpr uint64_t kHeaderBytes = 6 * kWordBytes;
        constexpr uint64_t kMaxFileBytes = 256 * 1024 * 1024;
        static_assert(sizeof(float) == sizeof(uint32_t) && std::numeric_limits<float>::is_iec559);

        uint64_t FileSize(uint64_t headerBytes, uint64_t vertexCount, uint64_t indexCount, uint32_t channels) noexcept
        {
            const uint64_t wordsPerVertex = 3 + ((channels & kNormalChannel) != 0 ? 3 : 0) +
                ((channels & kUvChannel) != 0 ? 2 : 0) + ((channels & kColorChannel) != 0 ? 4 : 0);
            return headerBytes + kWordBytes * (vertexCount * wordsPerVertex + indexCount);
        }

        std::runtime_error FileError(const std::filesystem::path& path, const char* reason)
        {
            const auto utf8Path = path.u8string();
            return std::runtime_error("Static mesh '" + std::string(utf8Path.begin(), utf8Path.end()) + "': " + reason);
        }

        template<std::size_t Count>
        void WriteWords(std::ostream& stream, const std::array<uint32_t, Count>& words)
        {
            std::array<unsigned char, Count * 4> bytes;
            for (std::size_t index = 0; index < Count; ++index)
            {
                for (unsigned shift = 0; shift < 4; ++shift)
                {
                    bytes[index * 4 + shift] = static_cast<unsigned char>(words[index] >> (shift * 8));
                }
            }
            stream.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        }

        template<std::size_t Count>
        std::array<uint32_t, Count> ReadWords(std::istream& stream, const std::filesystem::path& path)
        {
            std::array<unsigned char, Count * 4> bytes;
            if (!stream.read(reinterpret_cast<char*>(bytes.data()), bytes.size()))
            {
                throw FileError(path, "unexpected end of file or read failure.");
            }

            std::array<uint32_t, Count> words{};
            for (std::size_t index = 0; index < Count; ++index)
            {
                for (unsigned shift = 0; shift < 4; ++shift)
                {
                    words[index] |= static_cast<uint32_t>(bytes[index * 4 + shift]) << (shift * 8);
                }
            }
            return words;
        }

        template<std::size_t Count>
        std::array<float, Count> ReadComponents(std::istream& stream, const std::filesystem::path& path)
        {
            const auto words = ReadWords<Count>(stream, path);
            std::array<float, Count> values;
            for (std::size_t index = 0; index < Count; ++index)
            {
                const float value = std::bit_cast<float>(words[index]);
                if (!std::isfinite(value))
                {
                    throw FileError(path, "mesh contains a non-finite vertex component.");
                }
                values[index] = value;
            }
            return values;
        }

        template<std::size_t Count>
        std::vector<Vector<float, Count>> ReadChannel(
            std::istream& stream, const std::filesystem::path& path, uint32_t vertexCount)
        {
            std::vector<Vector<float, Count>> values;
            values.reserve(vertexCount);
            for (uint32_t vertex = 0; vertex < vertexCount; ++vertex)
            {
                Vector<float, Count> value;
                value.Values = ReadComponents<Count>(stream, path);
                values.push_back(value);
            }
            return values;
        }

        template<std::size_t Count>
        void WriteChannel(
            std::ostream& stream, const std::filesystem::path& path, std::span<const Vector<float, Count>> values)
        {
            for (const auto& value : values)
            {
                std::array<uint32_t, Count> words;
                for (std::size_t index = 0; index < Count; ++index)
                {
                    if (!std::isfinite(value[index]))
                    {
                        throw FileError(path, "mesh contains a non-finite vertex component.");
                    }
                    words[index] = std::bit_cast<uint32_t>(value[index]);
                }
                WriteWords(stream, words);
            }
        }

        std::filesystem::path CreateTemporaryDirectory(const std::filesystem::path& path)
        {
            std::random_device random;
            for (int attempt = 0; attempt < 16; ++attempt)
            {
                const auto temporary = path.parent_path() / (".libeasset-" + std::to_string(random()));
                std::error_code error;
                if (std::filesystem::create_directory(temporary, error))
                {
                    return temporary;
                }
                if (error && error != std::errc::file_exists)
                {
                    throw FileError(path, "could not create a temporary directory for saving.");
                }
            }
            throw FileError(path, "could not reserve a temporary directory for saving.");
        }
    }

    void SaveStaticMesh(const std::filesystem::path& path, const StaticMesh& mesh)
    {
        const auto positions = mesh.GetPositions();
        const auto indices = mesh.GetIndices();
        const auto normals = mesh.GetNormals();
        const auto uv0 = mesh.GetUv0();
        const auto colors0 = mesh.GetColors0();
        const uint32_t channels = (normals.empty() ? 0 : kNormalChannel) | (uv0.empty() ? 0 : kUvChannel) |
            (colors0.empty() ? 0 : kColorChannel);
        if (positions.size() > std::numeric_limits<uint32_t>::max() ||
            indices.size() > std::numeric_limits<uint32_t>::max() ||
            FileSize(kHeaderBytes, positions.size(), indices.size(), channels) > kMaxFileBytes)
        {
            throw FileError(path, "mesh exceeds the file size limit.");
        }

        const auto temporaryDirectory = CreateTemporaryDirectory(path);
        const auto temporaryFile = temporaryDirectory / "mesh";
        std::error_code ignored;
        try
        {
            std::ofstream stream(temporaryFile, std::ios::binary);
            if (!stream)
            {
                throw FileError(path, "could not open the temporary file for writing.");
            }
            WriteWords(stream, std::array
            {
                kMagic, kStaticMesh, kVersion, static_cast<uint32_t>(positions.size()),
                static_cast<uint32_t>(indices.size()), channels,
            });
            WriteChannel(stream, path, positions);
            WriteChannel(stream, path, normals);
            WriteChannel(stream, path, uv0);
            WriteChannel(stream, path, colors0);
            for (const auto index : indices)
            {
                WriteWords(stream, std::array
                {
                    index,
                });
            }
            stream.close();
            if (!stream)
            {
                throw FileError(path, "could not finish writing the mesh.");
            }
            std::error_code error;
            std::filesystem::rename(temporaryFile, path, error);
            if (error)
            {
                throw FileError(path, ("could not replace the destination: " + error.message()).c_str());
            }
        }
        catch (...)
        {
            std::filesystem::remove(temporaryFile, ignored);
            std::filesystem::remove(temporaryDirectory, ignored);
            throw;
        }
        std::filesystem::remove(temporaryDirectory, ignored);
    }

    SharedRef<StaticMesh> LoadStaticMesh(const std::filesystem::path& path)
    {
        auto metadata = LoadAssetMetadata(path);
        if (metadata.Type != kStaticMeshAssetType)
        {
            throw FileError(path, "metadata does not describe a static mesh.");
        }

        std::ifstream stream(path, std::ios::binary | std::ios::ate);
        if (!stream)
        {
            throw FileError(path, "could not open the file for reading.");
        }
        const auto size = static_cast<std::streamoff>(stream.tellg());
        if (size < static_cast<std::streamoff>(kLegacyHeaderBytes) ||
            size > static_cast<std::streamoff>(kMaxFileBytes))
        {
            throw FileError(path, "file size is outside the supported range.");
        }
        stream.seekg(0);
        const auto [magic, kind, version, vertexCount, indexCount] = ReadWords<5>(stream, path);
        if (magic != kMagic || kind != kStaticMesh || (version != kLegacyVersion && version != kVersion))
        {
            throw FileError(path, "unsupported asset type or static mesh version.");
        }
        const bool isLegacy = version == kLegacyVersion;
        const auto channels = isLegacy ? kNormalChannel | kUvChannel : ReadWords<1>(stream, path)[0];
        if ((channels & ~kKnownChannels) != 0)
        {
            throw FileError(path, "mesh contains unsupported vertex channels.");
        }
        if (vertexCount == 0 || indexCount == 0 || indexCount % 3 != 0 ||
            FileSize(isLegacy ? kLegacyHeaderBytes : kHeaderBytes, vertexCount, indexCount, channels) !=
                static_cast<uint64_t>(size))
        {
            throw FileError(path, "vertex or index counts do not match a complete triangle list of this file size.");
        }

        StaticMeshData data;
        if (isLegacy)
        {
            data.Positions.reserve(vertexCount);
            data.Normals.reserve(vertexCount);
            data.Uv0.reserve(vertexCount);
            for (uint32_t vertex = 0; vertex < vertexCount; ++vertex)
            {
                const auto values = ReadComponents<8>(stream, path);
                data.Positions.emplace_back(values[0], values[1], values[2]);
                data.Normals.emplace_back(values[3], values[4], values[5]);
                data.Uv0.emplace_back(values[6], values[7]);
            }
        }
        else
        {
            data.Positions = ReadChannel<3>(stream, path, vertexCount);
            if ((channels & kNormalChannel) != 0)
            {
                data.Normals = ReadChannel<3>(stream, path, vertexCount);
            }
            if ((channels & kUvChannel) != 0)
            {
                data.Uv0 = ReadChannel<2>(stream, path, vertexCount);
            }
            if ((channels & kColorChannel) != 0)
            {
                data.Colors0 = ReadChannel<4>(stream, path, vertexCount);
            }
        }

        data.Indices.reserve(indexCount);
        for (uint32_t index = 0; index < indexCount; ++index)
        {
            data.Indices.push_back(ReadWords<1>(stream, path)[0]);
        }
        try
        {
            return MakeShared<StaticMesh>(std::move(data), std::move(metadata.Guid));
        }
        catch (const std::invalid_argument& error)
        {
            throw FileError(path, error.what());
        }
    }
}
