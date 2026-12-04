#include "ShaderPlatform.hlsli"

struct SkinVertex
{
    float4 Position;
    float4 Normal;
    uint4 Joints;
    float4 Weights;
};

struct SkinningConstants
{
    uint VertexCount;
    float Red;
    float Green;
    float Blue;
};

LIBE_PUSH_CONSTANT(SkinningConstants, Skinning, 0);
LIBE_BINDING(0, 0) StructuredBuffer<SkinVertex> BindVertices : register(t0);
LIBE_BINDING(2, 0) StructuredBuffer<float4> PaletteRows : register(t2);
LIBE_BINDING(3, 0)
RWByteAddressBuffer OutputVertices : register(u0);

[numthreads(64, 1, 1)]
void SkinVertices(uint3 thread : SV_DispatchThreadID)
{
    const uint index = thread.x + thread.y * (65535u * 64u);
    if (index >= Skinning.VertexCount)
    {
        return;
    }

    const SkinVertex input = BindVertices[index];
    precise float3 x = 0.0f;
    precise float3 y = 0.0f;
    precise float3 z = 0.0f;
    precise float3 translation = 0.0f;
    [unroll]
    for (uint slot = 0; slot < 4; ++slot)
    {
        const uint row = input.Joints[slot] * 4u;
        const float weight = input.Weights[slot];
        x += PaletteRows[row].xyz * weight;
        y += PaletteRows[row + 1u].xyz * weight;
        z += PaletteRows[row + 2u].xyz * weight;
        translation += PaletteRows[row + 3u].xyz * weight;
    }

    precise float3 position = x * input.Position.x + y * input.Position.y + z * input.Position.z + translation;
    const float3 cofactorX = cross(y, z);
    const float3 transformed = cofactorX * input.Normal.x + cross(z, x) * input.Normal.y + cross(x, y) * input.Normal.z;
    const float lengthSquared = dot(transformed, transformed);
    const float3 normal = lengthSquared > 0.0f && isfinite(lengthSquared)
        ? transformed * ((dot(x, cofactorX) < 0.0f ? -1.0f : 1.0f) * rsqrt(lengthSquared))
        : float3(0.0f, 0.0f, 0.0f);

    // A triangle-list vertex stream followed by contiguous float4 normals for the ray surface table.
    const uint vertexOffset = index * 36u;
    OutputVertices.Store3(vertexOffset, asuint(position));
    OutputVertices.Store3(vertexOffset + 12u, asuint(float3(Skinning.Red, Skinning.Green, Skinning.Blue)));
    OutputVertices.Store3(vertexOffset + 24u, asuint(normal));
    OutputVertices.Store4(Skinning.VertexCount * 36u + index * 16u, asuint(float4(normal, 0.0f)));
}
