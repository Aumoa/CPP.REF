// Shared by the HLSL and Metal opaque passes. ReadShadowDepth fetches a single texel.
float3 GetShadowCoordinate(float4 position)
{
    const float3 light = position.xyz / max(position.w, 1e-6);
    return float3(light.xy * float2(0.5, -0.5) + 0.5, light.z);
}

float2 GetReceiverDepthGradient(float3 dx, float3 dy)
{
    // Solve for the receiver's depth gradient in shadow UV space.
    const float determinant = dx.x * dy.y - dx.y * dy.x;
    const float scale = max(dot(dx.xy, dx.xy), dot(dy.xy, dy.xy));
    if (abs(determinant) <= max(1e-6 * scale, 1e-20))
    {
        return float2(0.0, 0.0);
    }
    return float2(dx.z * dy.y - dx.y * dy.z, dx.x * dy.z - dx.z * dy.x) / determinant;
}

float ShadowDepthGap(ShadowMapTexture map, float2 center, int2 dimensions, float2 offset,
    float receiverDepth, float2 depthGradient)
{
    const int2 texel = clamp(int2(floor(center + offset)), int2(0, 0), dimensions - 1);
    const float2 texelDelta = float2(texel) + 0.5 - center;
    const float sampleReceiverDepth = receiverDepth + dot(depthGradient, texelDelta);
    return sampleReceiverDepth - ReadShadowDepth(map, texel);
}

float ShadowVisibility(ShadowMapTexture map, int2 dimensions, float3 coordinate, float2 depthGradient,
    float2 penumbraTexelsPerDepth, float diffuse)
{
    if (any(coordinate < 0.0) || any(coordinate > 1.0))
    {
        return 1.0;
    }

    const int kBlockerSamples = 12;
    const int kFilterSamples = 16;
    const float kMaxRadiusTexels = 16.0;
    // Fixed disk pattern with a center sample and taps at several radii.
    const float2 offsets[kFilterSamples] =
    {
        float2(0.000, 0.000), float2(-0.326, -0.406), float2(-0.840, -0.074), float2(-0.696, 0.457),
        float2(-0.203, 0.621), float2(0.087, -0.904), float2(0.451, -0.638), float2(0.866, 0.158),
        float2(0.669, 0.496), float2(0.214, 0.870), float2(-0.525, -0.779), float2(0.281, 0.234),
        float2(-0.439, 0.291), float2(0.228, -0.291), float2(-0.129, -0.681), float2(0.650, -0.223),
    };
    const float2 center = coordinate.xy * float2(dimensions);
    const float2 depthGradientPerTexel = depthGradient / float2(dimensions);
    const float bias = 0.00025 + 0.00125 * (1.0 - diffuse);
    // The light-space near plane bounds the maximum possible gap for the blocker search.
    const float2 searchRadius = clamp(coordinate.z * penumbraTexelsPerDepth, 1.0, kMaxRadiusTexels);
    float blockerGapSum = 0.0;
    int blockerCount = 0;
    for (int i = 0; i < kBlockerSamples; ++i)
    {
        const float gap = ShadowDepthGap(map, center, dimensions, offsets[i] * searchRadius,
            coordinate.z, depthGradientPerTexel);
        blockerGapSum += gap > bias ? gap : 0.0;
        blockerCount += gap > bias ? 1 : 0;
    }
    if (blockerCount == 0)
    {
        return 1.0;
    }

    const float averageGap = blockerGapSum / float(blockerCount);
    const float2 radius = clamp(averageGap * penumbraTexelsPerDepth, 1.0, kMaxRadiusTexels);
    float visible = 0.0;
    for (int i = 0; i < kFilterSamples; ++i)
    {
        const float gap = ShadowDepthGap(map, center, dimensions, offsets[i] * radius,
            coordinate.z, depthGradientPerTexel);
        visible += gap <= bias ? 1.0 : 0.0;
    }
    return visible / float(kFilterSamples);
}
