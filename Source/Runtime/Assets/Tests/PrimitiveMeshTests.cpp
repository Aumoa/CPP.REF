#include "AssetMetadata.h"
#include "AssetRegistry.h"
#include "StaticMeshFile.h"
#include "Type.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <utility>

namespace
{
    void Require(bool condition, const char* message)
    {
        if (!condition)
        {
            throw std::runtime_error(message);
        }
    }

    void CheckTriangles(const libe::StaticMesh& mesh)
    {
        using libe::Vector3f;
        const auto positions = mesh.GetPositions();
        const auto normals = mesh.GetNormals();
        const auto indices = mesh.GetIndices();
        Require(normals.size() == positions.size() && mesh.GetUv0().size() == positions.size() &&
            mesh.GetColors0().empty(), "A v1 primitive did not preserve its channel layout.");

        for (std::size_t index = 0; index < indices.size(); index += 3)
        {
            const auto a = indices[index];
            const auto b = indices[index + 1];
            const auto c = indices[index + 2];
            const Vector3f face = Vector3f::Cross(positions[b] - positions[a], positions[c] - positions[a]);
            Require(Vector3f::Dot(face, normals[a] + normals[b] + normals[c]) > 0.0f,
                "Primitive mesh contains a degenerate or reversed triangle.");
        }
    }

    void CheckFileRoundTrip(const libe::StaticMesh& mesh)
    {
        using namespace libe;
        const auto path = std::filesystem::current_path() / "Artifacts" / "mesh-round-trip.libeasset";
        const auto metadataPath = GetAssetMetadataPath(path);
        constexpr auto guid = "107e9150-4994-4f4c-a49c-de9344abfd99";
        {
            std::ofstream metadata(metadataPath, std::ios::binary);
            metadata << "# Test settings\r\nversion: 1\r\nguid: " << guid <<
                "\r\ntype: StaticMesh\r\nsettings:\r\n  source: \"Preview: #Mesh\" # Retained value\r\n";
        }
        const auto positions = mesh.GetPositions();
        const auto indices = mesh.GetIndices();
        const auto coloredMesh = MakeShared<StaticMesh>(StaticMeshData
        {
            .Positions = std::vector(positions.begin(), positions.end()),
            .Indices = std::vector(indices.begin(), indices.end()),
            .Colors0 = std::vector(positions.size(), Vector4f(0.125f, 0.5f, 0.75f, 0.25f)),
        });
        SaveStaticMesh(path, mesh);
        const auto full = LoadStaticMesh(path);
        Require(std::ranges::equal(mesh.GetNormals(), full->GetNormals()) &&
            std::ranges::equal(mesh.GetUv0(), full->GetUv0()) && full->GetColors0().empty(),
            "The v2 writer changed the legacy mesh channels.");
        SaveStaticMesh(path, *coloredMesh);
        const auto metadata = LoadAssetMetadata(path);
        Require(metadata.Guid == guid && metadata.Settings.at("source") == "Preview: #Mesh",
            "Replacing the mesh changed its metadata.");
        const auto loaded = LoadStaticMesh(path);
        Require(std::ranges::equal(mesh.GetIndices(), loaded->GetIndices()), "Mesh indices changed on disk.");
        Require(std::ranges::equal(positions, loaded->GetPositions()) &&
            std::ranges::equal(coloredMesh->GetColors0(), loaded->GetColors0()) &&
            loaded->GetNormals().empty() && loaded->GetUv0().empty(), "The sparse v2 vertex channels changed on disk.");

        StaticMeshData invalidData
        {
            .Positions = std::vector(positions.begin(), positions.end()),
            .Indices = std::vector(indices.begin(), indices.end()),
        };
        invalidData.Positions.front()[0] = std::numeric_limits<float>::infinity();
        const auto invalidMesh = MakeShared<StaticMesh>(std::move(invalidData));
        bool refused = false;
        try
        {
            SaveStaticMesh(path, *invalidMesh);
        }
        catch (const std::runtime_error&)
        {
            refused = true;
        }
        Require(refused && std::ranges::equal(indices, LoadStaticMesh(path)->GetIndices()),
            "A failed save removed or replaced the previous mesh.");

        // Keep the header and counts valid while putting an out-of-range index in the payload.
        std::fstream file(path, std::ios::binary | std::ios::in | std::ios::out);
        file.seekp(-4, std::ios::end);
        file.write("\xff\xff\xff\xff", 4);
        file.close();
        Require(static_cast<bool>(file), "Could not corrupt the mesh fixture.");
        refused = false;
        try
        {
            LoadStaticMesh(path);
        }
        catch (const std::runtime_error&)
        {
            refused = true;
        }
        Require(refused, "The mesh loader accepted a corrupt index.");
        SaveStaticMesh(path, mesh);
        {
            std::ofstream metadataFile(metadataPath, std::ios::binary | std::ios::app);
            metadataFile << "---\nversion: 1\n";
        }
        refused = false;
        try
        {
            LoadStaticMesh(path);
        }
        catch (const std::runtime_error&)
        {
            refused = true;
        }
        Require(refused, "The mesh loader accepted multiple metadata documents.");
        std::filesystem::remove(metadataPath);
        refused = false;
        try
        {
            LoadStaticMesh(path);
        }
        catch (const std::runtime_error&)
        {
            refused = true;
        }
        Require(refused, "The mesh loader accepted a payload with missing metadata.");
        std::filesystem::remove(path);
    }

    void CheckGuidResolution(const libe::StaticMesh& mesh)
    {
        using namespace libe;
        namespace fs = std::filesystem;
        const auto root = fs::current_path() / "Artifacts" / "mesh-guid-resolution";
        const auto relocatedDirectory = root / "Moved";
        fs::create_directories(relocatedDirectory);
        const auto original = root / "Original.libeasset";
        const auto relocated = relocatedDirectory / "Renamed.libeasset";
        constexpr auto guid = "edce836d-3a66-4ec7-b00f-8edf290022ac";
        {
            std::ofstream metadata(GetAssetMetadataPath(original), std::ios::binary);
            metadata << "version: 1\nguid: " << guid << "\ntype: StaticMesh\n";
        }
        SaveStaticMesh(original, mesh);

        AssetRegistry registry({root, relocatedDirectory, root / "Missing"});
        Require(registry.Refresh().empty() && registry.LoadStaticMesh(guid)->GetGuid() == guid,
            "The original GUID did not resolve.");

        fs::rename(original, relocated);
        fs::rename(GetAssetMetadataPath(original), GetAssetMetadataPath(relocated));
        Require(registry.Refresh().empty() && registry.FindPath(guid) == fs::canonical(relocated),
            "The GUID did not follow the moved and renamed asset.");
        Require(std::ranges::equal(registry.LoadStaticMesh(guid)->GetIndices(), mesh.GetIndices()),
            "The relocated asset did not load through the original GUID.");

        // Replacing an indexed path must never resolve the old GUID to the new asset.
        fs::copy_file(relocated, original);
        fs::copy_file(GetAssetMetadataPath(relocated), GetAssetMetadataPath(original));
        {
            std::ofstream metadata(GetAssetMetadataPath(relocated), std::ios::binary | std::ios::trunc);
            metadata << "version: 1\nguid: e1c60d29-2a3a-4bd7-b712-8008ee455f15\ntype: StaticMesh\n";
        }
        bool refused = false;
        try
        {
            registry.LoadStaticMesh(guid);
        }
        catch (const std::runtime_error&)
        {
            refused = true;
        }
        Require(refused, "A stale GUID resolved to a different asset.");

        fs::copy_file(GetAssetMetadataPath(original), GetAssetMetadataPath(relocated),
            fs::copy_options::overwrite_existing);
        Require(registry.Refresh().size() == 1 && !registry.FindPath(guid), "Duplicate GUID remained resolvable.");
        fs::remove(original);
        fs::remove(GetAssetMetadataPath(original));
        Require(registry.Refresh().empty() && registry.LoadStaticMesh(guid)->GetGuid() == guid,
            "Removing the duplicate did not restore the original reference.");

        fs::remove(relocated);
        fs::remove(GetAssetMetadataPath(relocated));
        fs::remove(relocatedDirectory);
        fs::remove(root);
    }
}

int RunPrimitiveMeshTests()
{
    using namespace libe;
    const std::filesystem::path directory = "Assets/Meshes/Primitives";
    const auto box = LoadStaticMesh(directory / "Box.libeasset");
    const auto sphere = LoadStaticMesh(directory / "Sphere.libeasset");
    const auto plane = LoadStaticMesh(directory / "Plane.libeasset");
    const auto boxGuid = LoadAssetMetadata(directory / "Box.libeasset").Guid;
    const auto sphereGuid = LoadAssetMetadata(directory / "Sphere.libeasset").Guid;
    const auto planeGuid = LoadAssetMetadata(directory / "Plane.libeasset").Guid;
    Require(boxGuid != sphereGuid && boxGuid != planeGuid && sphereGuid != planeGuid,
        "Engine primitives share a GUID.");

    Require(box->GetType() == StaticMesh::StaticType() &&
        StaticMesh::StaticType()->GetBaseType() == MeshAsset::StaticType() &&
        MeshAsset::StaticType()->GetBaseType() == Asset::StaticType(), "Unexpected mesh type hierarchy.");
    Require(box->GetPositions().size() == 24 && box->GetIndices().size() == 36, "Unexpected box dimensions.");
    for (const auto& position : box->GetPositions())
    {
        Require(std::abs(position[0]) == 0.5f && std::abs(position[1]) == 0.5f &&
            std::abs(position[2]) == 0.5f, "The box is not centered with unit dimensions.");
    }

    const auto planePositions = plane->GetPositions();
    const auto planeNormals = plane->GetNormals();
    Require(planePositions.size() == 4 && planeNormals.size() == 4 && plane->GetIndices().size() == 6,
        "Unexpected plane dimensions or normals.");
    for (std::size_t index = 0; index < planePositions.size(); ++index)
    {
        Require(planePositions[index][1] == 0.0f && planeNormals[index] == Vector3f(0.0f, 1.0f, 0.0f),
            "The plane does not face up on the XZ plane.");
    }

    const auto spherePositions = sphere->GetPositions();
    const auto sphereNormals = sphere->GetNormals();
    const auto sphereUv = sphere->GetUv0();
    Require(spherePositions.size() == 33 * 17 && sphereNormals.size() == spherePositions.size() &&
        sphereUv.size() == spherePositions.size() && sphere->GetIndices().size() == 6 * 32 * 15,
        "Unexpected sphere topology.");
    for (std::size_t index = 0; index < spherePositions.size(); ++index)
    {
        const auto& position = spherePositions[index];
        Require(std::abs(position.LengthSquared() - 0.25f) < 1e-6f &&
            position == sphereNormals[index] * 0.5f, "The sphere has an incorrect radius or normal.");
    }
    for (std::size_t row = 0; row < 17; ++row)
    {
        const auto first = row * 33;
        const auto last = first + 32;
        Require(spherePositions[first] == spherePositions[last] && sphereUv[first][0] == 0.0f && sphereUv[last][0] == 1.0f,
            "The sphere does not have a split UV seam.");
    }

    CheckTriangles(*box);
    CheckTriangles(*sphere);
    CheckTriangles(*plane);
    CheckFileRoundTrip(*sphere);
    CheckGuidResolution(*sphere);
    return 0;
}
