// One RGBA32F texel stores octahedral world normal, RGB8 linear albedo, and device depth.
float2 OctSign(float2 value)
{
    return float2(value.x < 0.0 ? -1.0 : 1.0, value.y < 0.0 ? -1.0 : 1.0);
}

float4 PackSurface(float3 normal, float3 color, float depth)
{
    const float sum = abs(normal.x) + abs(normal.y) + abs(normal.z);
    const float3 n = normal / max(sum, 1e-20);
    const float2 oct = n.z < 0.0 ? (1.0 - abs(n.yx)) * OctSign(n.xy) : n.xy;
    const uint3 rgb = uint3(round(saturate(color) * 255.0));
    const uint packed = rgb.x | (rgb.y << 8) | (rgb.z << 16);
    return float4(sum > 0.0 ? oct : float2(2.0, 2.0), float(packed), depth);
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
