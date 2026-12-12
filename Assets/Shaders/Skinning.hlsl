#include "ShaderPlatform.hlsli"

struct SkinVertex
{
    float3 Position;
    float U;
    float3 Normal;
    float V;
    uint4 Joints;
    float4 Weights;
};

struct SkinningConstants
{
    uint VertexCount;
};

LIBE_PUSH_CONSTANT(SkinningConstants, Skinning, 0);
LIBE_BINDING(0, 0) StructuredBuffer<SkinVertex> BindVertices : register(t0);
LIBE_BINDING(2, 0) StructuredBuffer<float4> PaletteRows : register(t2);
LIBE_BINDING(3, 0)
RWByteAddressBuffer OutputVertices : register(u0);

void PoseVertex(SkinVertex input, uint firstPaletteRow, out float3 posedPosition, out float3 normal)
{
    precise float3 x = 0.0f;
    precise float3 y = 0.0f;
    precise float3 z = 0.0f;
    precise float3 translation = 0.0f;
    [unroll]
    for (uint slot = 0; slot < 4; ++slot)
    {
        const uint row = firstPaletteRow + input.Joints[slot] * 4u;
        const float weight = input.Weights[slot];
        x += PaletteRows[row].xyz * weight;
        y += PaletteRows[row + 1u].xyz * weight;
        z += PaletteRows[row + 2u].xyz * weight;
        translation += PaletteRows[row + 3u].xyz * weight;
    }

    precise float3 position = x * input.Position.x + y * input.Position.y + z * input.Position.z + translation;
    posedPosition = position;
    const float3 cofactorX = cross(y, z);
    const float3 transformed = cofactorX * input.Normal.x + cross(z, x) * input.Normal.y + cross(x, y) * input.Normal.z;
    const float lengthSquared = dot(transformed, transformed);
    normal = lengthSquared > 0.0f && isfinite(lengthSquared)
        ? transformed * ((dot(x, cofactorX) < 0.0f ? -1.0f : 1.0f) * rsqrt(lengthSquared))
        : float3(0.0f, 0.0f, 0.0f);
}

[numthreads(64, 1, 1)]
void SkinVertices(uint3 thread : SV_DispatchThreadID)
{
    const uint index = thread.x + thread.y * (65535u * 64u);
    if (index >= Skinning.VertexCount)
    {
        return;
    }

    const SkinVertex input = BindVertices[index];
    float3 position = input.Position;
    float3 normal = input.Normal;
#if defined(LIBE_SURFACE_VERTEX_OFFSET)
    // Material data and the pose flag occupy the first four rows of this variant's upload.
    if (PaletteRows[2].x != 0.0)
    {
        PoseVertex(input, 4u, position, normal);
    }
    const float4 properties[2] = {PaletteRows[0], PaletteRows[1]};
    position += LIBE_SURFACE_VERTEX_OFFSET(float2(input.U, input.V), ReadMaterialParameters(properties));
#else
    PoseVertex(input, 0u, position, normal);
#endif

    // A triangle-list vertex stream followed by contiguous float4 normals for the ray surface table.
    const uint vertexOffset = index * 36u;
    OutputVertices.Store3(vertexOffset, asuint(position));
    OutputVertices.Store3(vertexOffset + 12u, asuint(float3(input.U, input.V, 0.0f)));
    OutputVertices.Store3(vertexOffset + 24u, asuint(normal));
    OutputVertices.Store4(Skinning.VertexCount * 36u + index * 16u, asuint(float4(normal, 0.0f)));
}
