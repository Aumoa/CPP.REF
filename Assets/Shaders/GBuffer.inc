// One RGBA32F texel stores octahedral world normal or an Unlit marker, RGB8 linear albedo, and device depth.
static const float kUnlitSurface = 3.0;

float2 OctSign(float2 value)
{
    return float2(value.x < 0.0 ? -1.0 : 1.0, value.y < 0.0 ? -1.0 : 1.0);
}

float PackAlbedo(float3 color)
{
    const uint3 rgb = uint3(round(saturate(color) * 255.0));
    return float(rgb.x | (rgb.y << 8) | (rgb.z << 16));
}

float4 PackSurface(float3 normal, float3 color, float depth)
{
    const float sum = abs(normal.x) + abs(normal.y) + abs(normal.z);
    const float3 n = normal / max(sum, 1e-20);
    const float2 oct = n.z < 0.0 ? (1.0 - abs(n.yx)) * OctSign(n.xy) : n.xy;
    return float4(sum > 0.0 ? oct : float2(2.0, 2.0), PackAlbedo(color), depth);
}

float4 PackUnlitSurface(float3 color, float depth)
{
    return float4(kUnlitSurface, 0.0, PackAlbedo(color), depth);
}

bool IsUnlitSurface(float4 surface)
{
    return surface.x == kUnlitSurface;
}

float3 UnpackNormal(float2 oct)
{
    if (oct.x > 1.0)
    {
        return float3(0.0, 0.0, 0.0);
    }
    const float z = 1.0 - abs(oct.x) - abs(oct.y);
    const float2 xy = z < 0.0 ? (1.0 - abs(oct.yx)) * OctSign(oct) : oct;
    return normalize(float3(xy, z));
}

float3 UnpackAlbedo(float packed)
{
    const uint rgb = uint(packed);
    return float3(rgb & 255u, (rgb >> 8) & 255u, (rgb >> 16) & 255u) / 255.0;
}
