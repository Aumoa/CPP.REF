#include "StaticMeshFile.h"
#include "AssetMetadata.h"

#include <algorithm>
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
        // components per vertex (position, normal, UV) and uint32 indices. All little endian.
        constexpr uint32_t kMagic = 0x4542494c;
        constexpr uint32_t kStaticMesh = 0x4853454d;
        constexpr uint32_t kVersion = 1;
        constexpr uint64_t kHeaderBytes = 20;
        constexpr uint64_t kVertexBytes = 32;
        constexpr uint64_t kIndexBytes = 4;
        constexpr uint64_t kMaxFileBytes = 256 * 1024 * 1024;
        static_assert(sizeof(float) == sizeof(uint32_t) && std::numeric_limits<float>::is_iec559);

        uint64_t FileSize(uint64_t vertexCount, uint64_t indexCount) noexcept
        {
            return kHeaderBytes + vertexCount * kVertexBytes + indexCount * kIndexBytes;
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

    void SaveStaticMesh(const std::filesystem::path& path, const StaticMeshAsset& mesh)
    {
        const auto vertices = mesh.GetVertices();
        const auto indices = mesh.GetIndices();
        if (vertices.size() > std::numeric_limits<uint32_t>::max() ||
            indices.size() > std::numeric_limits<uint32_t>::max() ||
            FileSize(vertices.size(), indices.size()) > kMaxFileBytes)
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
                kMagic, kStaticMesh, kVersion, static_cast<uint32_t>(vertices.size()), static_cast<uint32_t>(indices.size()),
            });
            for (const auto& vertex : vertices)
            {
                const std::array fields
                {
                    vertex.Position[0], vertex.Position[1], vertex.Position[2],
                    vertex.Normal[0], vertex.Normal[1], vertex.Normal[2], vertex.Uv[0], vertex.Uv[1],
                };
                std::array<uint32_t, fields.size()> words;
                for (std::size_t index = 0; index < fields.size(); ++index)
                {
                    if (!std::isfinite(fields[index]))
                    {
                        throw FileError(path, "mesh contains a non-finite vertex component.");
                    }
                    words[index] = std::bit_cast<uint32_t>(fields[index]);
                }
                WriteWords(stream, words);
            }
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

    SharedRef<StaticMeshAsset> LoadStaticMesh(const std::filesystem::path& path)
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
        if (size < static_cast<std::streamoff>(kHeaderBytes) || size > static_cast<std::streamoff>(kMaxFileBytes))
        {
            throw FileError(path, "file size is outside the supported range.");
        }
        stream.seekg(0);
        const auto [magic, kind, version, vertexCount, indexCount] = ReadWords<5>(stream, path);
        if (magic != kMagic || kind != kStaticMesh || version != kVersion)
        {
            throw FileError(path, "unsupported asset type or static mesh version.");
        }
        if (vertexCount == 0 || indexCount == 0 || indexCount % 3 != 0 ||
            FileSize(vertexCount, indexCount) != static_cast<uint64_t>(size))
        {
            throw FileError(path, "vertex or index counts do not match a complete triangle list of this file size.");
        }

        std::vector<StaticMeshVertex> vertices;
        vertices.reserve(vertexCount);
        for (uint32_t vertex = 0; vertex < vertexCount; ++vertex)
        {
            const auto words = ReadWords<8>(stream, path);
            std::array<float, words.size()> values;
            std::ranges::transform(words, values.begin(), std::bit_cast<float, uint32_t>);
            if (!std::ranges::all_of(values, [](float value)
            {
                return std::isfinite(value);
            }))
            {
                throw FileError(path, "mesh contains a non-finite vertex component.");
            }
            vertices.push_back(
            {
                .Position = Vector3f(values[0], values[1], values[2]),
                .Normal = Vector3f(values[3], values[4], values[5]),
                .Uv = Vector2f(values[6], values[7]),
            });
        }

        std::vector<uint32_t> indices;
        indices.reserve(indexCount);
        for (uint32_t index = 0; index < indexCount; ++index)
        {
            indices.push_back(ReadWords<1>(stream, path)[0]);
        }
        try
        {
            return MakeShared<StaticMeshAsset>(std::move(vertices), std::move(indices), std::move(metadata.Guid));
        }
        catch (const std::invalid_argument& error)
        {
            throw FileError(path, error.what());
        }
    }
}
