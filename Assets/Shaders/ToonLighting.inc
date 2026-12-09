// The two narrow transitions preserve the bands while easing changes during animation.
float3 ShadeToon(float3 albedo, float3 normal, float3 towardLight, float3 towardViewer,
    float3 radiance, float2 visibility, float2 toonLighting = float2(-1.0, 0.0))
{
    const float shadowStrength = toonLighting.x;
    const bool separatesShadows = shadowStrength >= 0.0;
    const float formLight = dot(normal, towardLight) * 0.5 + 0.5;
    const float lightLevel = formLight * (separatesShadows ? 1.0 : visibility.x);
    const float midBand = smoothstep(0.34, 0.39, lightLevel);
    const float feather = 0.05 * toonLighting.y;
    const float litBand = smoothstep(0.58 - feather, 0.63 + feather, lightLevel);
    const float3 deepTone = float3(0.45, 0.45, 0.63);
    const float3 midTone = float3(0.73, 0.70, 0.84);
    float3 ramp = lerp(lerp(deepTone, midTone, midBand), 1.0, litBand);
    if (separatesShadows)
    {
        ramp = lerp(ramp, min(ramp, midTone), (1.0 - visibility.x) * saturate(shadowStrength));
    }
    const float3 lighting = lerp(deepTone, ramp, saturate(radiance));
    const float occlusion = lerp(0.83, 1.0, visibility.y);

    const float facing = saturate(dot(normal, towardViewer));
    const float rim = (1.0 - smoothstep(0.13, 0.28, facing)) * midBand;
    return albedo * lighting * occlusion + float3(0.40, 0.57, 0.88) * radiance * (0.12 * rim);
}

// A smooth proxy normal field supplied by the face mesh gives a single broad shadow shape.
float3 ShadeToonFace(float3 albedo, float3 normal, float3 towardLight, float3 radiance, float hairVisibility = 1.0)
{
    const float lit = smoothstep(0.00, 0.18, dot(normal, towardLight));
    const float3 shadowTint = float3(0.83, 0.70, 0.72);
    const float3 light = saturate(radiance);
    const float3 formShade = lerp(shadowTint, 1.0, lit * light);
    const float3 hairCoverage = (1.0 - hairVisibility) * lerp(0.65, 1.0, lit) * light;
    const float3 hairShade = lerp(1.0, float3(0.82, 0.75, 0.79), hairCoverage);
    return albedo * formShade * hairShade;
}
