#pragma once
#include "ShaderPlatform.hlsli"
#include "ScreenReflection.hlsli"

#if !LIBE_SHADER_RAY_QUERY && !LIBE_SHADER_RAY_DISPATCH
LIBE_BINDING(0, 0) Texture2D<float4> OpaqueSceneColor : register(t0);
LIBE_BINDING(0, 1) Texture2D<float4> OpaqueGeometry : register(t1);
#endif

struct SceneSample
{
    float3 Color;
    float Depth;
    bool Valid;
};

SceneSample SampleOpaqueScene(SurfaceInput input, float2 uv)
{
    SceneSample result = (SceneSample)0;
    result.Depth = -1.0;
    if (all(uv >= 0.0) && all(uv < 1.0))
    {
        const int2 pixel = int2(input.SceneViewport.xy) +
            min(int2(uv * input.SceneViewport.zw), int2(input.SceneViewport.zw) - 1);
#if LIBE_SHADER_RAY_QUERY || LIBE_SHADER_RAY_DISPATCH
        // Camera transparency binds the snapshot in the reflection atlas slot.
        const float z = Geometry.Load(int3(pixel, 0)).w;
        result.Color = RayBaseColors.Load(int3(pixel, 0)).rgb;
#else
        const float z = OpaqueGeometry.Load(int3(pixel, 0)).w;
        result.Color = OpaqueSceneColor.Load(int3(pixel, 0)).rgb;
#endif
        if (z >= 0.0)
        {
            result.Depth = LinearSurfaceDepth(z, input.DepthProjection);
            result.Valid = true;
        }
    }
    return result;
}

struct SceneReflection
{
    float3 Radiance;
    float Confidence;
};

SceneReflection SampleSceneReflection(SurfaceInput input, float3 normalWS, float roughness)
{
    SceneReflection result = (SceneReflection)0;
    roughness = saturate(roughness);
    if (input.ReflectionsEnabled == 0u || roughness >= 0.70)
    {
        return result;
    }

    const bool perspective = input.DepthProjection.z != 0.0;
    const float2 projection = input.DepthProjection.xy;
    const float scale = rcp(perspective ? projection.y : projection.x);
    const ScreenReflectionView view =
    {
        input.SceneViewport, input.SceneRight, input.SceneUp,
        -normalize(cross(input.SceneRight, input.SceneUp)), uint(perspective),
        scale, -(perspective ? projection.x : projection.y) * scale,
    };
    const float3 position = ReflectionPosition(view, input.ScreenUv, input.SurfaceDepth);
    const float3 incident = perspective ? normalize(position) : view.Forward;
    const float3 normal = NormalizeSurfaceNormal(normalWS);
    if (dot(incident, normal) >= 0.0)
    {
        return result;
    }

    ReflectionSample sample = (ReflectionSample)0;
    sample.Normal = normal;
    sample.Direction = reflect(incident, normal);
    sample.Origin = position + normal * 0.012;
    sample.Roughness = roughness;
    sample.Count = roughness > kGlossyReflectionStart ? 3u : 1u;
    const int2 receiver = int2(view.Viewport.xy + input.ScreenUv * view.Viewport.zw);
    const ReflectionCone cone = PrepareReflectionCone(sample, uint2(receiver));
    for (uint index = 0; index < sample.Count; ++index)
    {
        const float3 direction = ReflectionDirection(sample, cone, index);
        int2 pixel;
#if LIBE_SHADER_RAY_QUERY || LIBE_SHADER_RAY_DISPATCH
        const float weight = TraceScreenReflection(Geometry, view, sample.Origin, direction, receiver, pixel);
        if (weight > 0.0)
        {
            result.Radiance += weight * RayBaseColors.Load(int3(pixel, 0)).rgb;
        }
#else
        const float weight = TraceScreenReflection(OpaqueGeometry, view, sample.Origin, direction, receiver, pixel);
        if (weight > 0.0)
        {
            result.Radiance += weight * OpaqueSceneColor.Load(int3(pixel, 0)).rgb;
        }
#endif
        result.Confidence += weight;
    }

    // Normalize only the hits. The surface shader supplies its own environment for the remaining weight.
    result.Radiance /= max(result.Confidence, 1e-8);
    result.Confidence *= (1.0 - smoothstep(0.40, 0.70, roughness)) / float(sample.Count);
    return result;
}
