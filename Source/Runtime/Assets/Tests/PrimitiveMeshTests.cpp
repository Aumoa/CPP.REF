#include "PrimitiveMeshes.h"
#include "Type.h"

#include <cmath>
#include <cstddef>
#include <stdexcept>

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
}

int RunPrimitiveMeshTests()
{
    using namespace libe;
    const auto box = primitives::CreateBox();
    const auto sphere = primitives::CreateSphere();
    const auto plane = primitives::CreatePlane();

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
    return 0;
}
