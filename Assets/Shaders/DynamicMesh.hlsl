#include "ShaderPlatform.hlsli"

struct UpdateConstants
{
    uint VertexCount;
    uint EditCount;
    uint SharedCount;
    uint WriteNormals;
};

LIBE_PUSH_CONSTANT(UpdateConstants, Update, 0);
LIBE_BINDING(0, 0) ByteAddressBuffer Edits : register(t0);
LIBE_BINDING(3, 0) RWByteAddressBuffer Vertices : register(u0);

// Each source vertex owns a disjoint chain of expanded corners. The links
// follow the 36-byte raster vertices and the 16-byte ray normal rows.
uint NextCorner(uint corner)
{
    return Vertices.Load(Update.VertexCount * 52u + corner * 4u);
}

float3 ReadPosition(uint corner)
{
    return asfloat(Vertices.Load3(corner * 36u));
}

float3 FanNormal(uint first)
{
    precise float3 sum = 0.0f;
    for (uint i = first; i < Update.VertexCount; i = NextCorner(i))
    {
        uint base = i - i % 3u;
        float3 a = ReadPosition(base);
        sum += cross(ReadPosition(base + 1u) - a, ReadPosition(base + 2u) - a);
    }
    precise float magnitude = length(sum);
    return magnitude > 0.0f && isfinite(magnitude) ? sum / magnitude : 0.0f;
}

[numthreads(64, 1, 1)]
void UpdateFans(uint3 thread : SV_DispatchThreadID)
{
    uint index = thread.x + thread.y * (65535u * 64u);
    if (index >= Update.EditCount)
    {
        return;
    }

    uint first = Edits.Load(index * 16u);
    if (Update.WriteNormals == 0u)
    {
        uint3 position = Edits.Load3(index * 16u + 4u);
        for (uint i = first; i < Update.VertexCount; i = NextCorner(i))
        {
            Vertices.Store3(i * 36u, position);
        }
        return;
    }

    float3 normal;
    if (index < Update.SharedCount)
    {
        normal = asfloat(Edits.Load3(Update.EditCount * 16u + index * 12u));
    }
    else
    {
        normal = FanNormal(first);
    }
    for (uint corner = first; corner < Update.VertexCount; corner = NextCorner(corner))
    {
        Vertices.Store3(corner * 36u + 24u, asuint(normal));
        Vertices.Store4(Update.VertexCount * 36u + corner * 16u, asuint(float4(normal, 0.0f)));
    }
}
