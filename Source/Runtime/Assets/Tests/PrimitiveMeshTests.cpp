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

    void CheckTriangles(const libe::StaticMeshAsset& mesh)
    {
        using libe::Vector3f;
        const auto vertices = mesh.GetVertices();
        const auto indices = mesh.GetIndices();

        for (std::size_t index = 0; index < indices.size(); index += 3)
        {
            const auto& a = vertices[indices[index]];
            const auto& b = vertices[indices[index + 1]];
            const auto& c = vertices[indices[index + 2]];
            const Vector3f face = Vector3f::Cross(b.Position - a.Position, c.Position - a.Position);
            Require(Vector3f::Dot(face, a.Normal + b.Normal + c.Normal) > 0.0f,
                "Primitive mesh contains a degenerate or reversed triangle.");
        }
    }

    void CheckFileRoundTrip(const libe::StaticMeshAsset& mesh)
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
        SaveStaticMesh(path, mesh);
        SaveStaticMesh(path, mesh);
        const auto metadata = LoadAssetMetadata(path);
        Require(metadata.Guid == guid && metadata.Settings.at("source") == "Preview: #Mesh",
            "Replacing the mesh changed its metadata.");
        const auto loaded = LoadStaticMesh(path);
        Require(std::ranges::equal(mesh.GetIndices(), loaded->GetIndices()), "Mesh indices changed on disk.");
        Require(std::ranges::equal(mesh.GetVertices(), loaded->GetVertices(), [](const auto& a, const auto& b)
        {
            return a.Position == b.Position && a.Normal == b.Normal && a.Uv == b.Uv;
        }), "Mesh vertices changed on disk.");

        const auto vertices = mesh.GetVertices();
        const auto indices = mesh.GetIndices();
        std::vector<StaticMeshVertex> invalidVertices(vertices.begin(), vertices.end());
        invalidVertices.front().Position[0] = std::numeric_limits<float>::infinity();
        const auto invalidMesh = MakeShared<StaticMeshAsset>(std::move(invalidVertices),
            std::vector<uint32_t>(indices.begin(), indices.end()));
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

    void CheckGuidResolution(const libe::StaticMeshAsset& mesh)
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

    Require(box->GetType() == StaticMeshAsset::StaticType() &&
        StaticMeshAsset::StaticType()->GetBaseType() == MeshAsset::StaticType() &&
        MeshAsset::StaticType()->GetBaseType() == Asset::StaticType(), "Unexpected mesh type hierarchy.");
    Require(box->GetVertices().size() == 24 && box->GetIndices().size() == 36, "Unexpected box dimensions.");
    for (const auto& vertex : box->GetVertices())
    {
        Require(std::abs(vertex.Position[0]) == 0.5f && std::abs(vertex.Position[1]) == 0.5f &&
            std::abs(vertex.Position[2]) == 0.5f, "The box is not centered with unit dimensions.");
    }

    Require(plane->GetVertices().size() == 4 && plane->GetIndices().size() == 6, "Unexpected plane dimensions.");
    for (const auto& vertex : plane->GetVertices())
    {
        Require(vertex.Position[1] == 0.0f && vertex.Normal == Vector3f(0.0f, 1.0f, 0.0f),
            "The plane does not face up on the XZ plane.");
    }

    const auto sphereVertices = sphere->GetVertices();
    Require(sphereVertices.size() == 33 * 17 && sphere->GetIndices().size() == 6 * 32 * 15,
        "Unexpected sphere topology.");
    for (const auto& vertex : sphereVertices)
    {
        Require(std::abs(vertex.Position.LengthSquared() - 0.25f) < 1e-6f &&
            vertex.Position == vertex.Normal * 0.5f, "The sphere has an incorrect radius or normal.");
    }
    for (std::size_t row = 0; row < 17; ++row)
    {
        const auto& first = sphereVertices[row * 33];
        const auto& last = sphereVertices[row * 33 + 32];
        Require(first.Position == last.Position && first.Uv[0] == 0.0f && last.Uv[0] == 1.0f,
            "The sphere does not have a split UV seam.");
    }

    CheckTriangles(*box);
    CheckTriangles(*sphere);
    CheckTriangles(*plane);
    CheckFileRoundTrip(*sphere);
    CheckGuidResolution(*sphere);
    return 0;
}
