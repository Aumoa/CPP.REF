#pragma once
#include "ShaderPlatform.hlsli"
#include "ScreenReflection.hlsli"

#if LIBE_SHADER_VULKAN && LIBE_SHADER_RAY_DISPATCH
LIBE_BINDING(5, 0) Texture2D<float4> OpaqueSceneColor : register(t8);
#elif LIBE_SHADER_RAY_QUERY || LIBE_SHADER_RAY_DISPATCH
LIBE_BINDING(0, 3) Texture2D<float4> OpaqueSceneColor : register(t8);
#else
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
        const float z = Geometry.Load(int3(pixel, 0)).w;
#else
        const float z = OpaqueGeometry.Load(int3(pixel, 0)).w;
#endif
        result.Color = OpaqueSceneColor.Load(int3(pixel, 0)).rgb;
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

ScreenReflectionView SceneSurfaceView(SurfaceInput input)
{
    const bool perspective = input.DepthProjection.z != 0.0;
    const float2 projection = input.DepthProjection.xy;
    const float scale = rcp(perspective ? projection.y : projection.x);
    const ScreenReflectionView view =
    {
        input.SceneViewport, input.SceneRight, input.SceneUp,
        -normalize(cross(input.SceneRight, input.SceneUp)), uint(perspective),
        scale, -(perspective ? projection.x : projection.y) * scale,
    };
    return view;
}

struct SceneTransmission
{
    float3 Radiance;
    float Distance;
    bool Valid;
};

SceneTransmission SampleSceneTransmission(SurfaceInput input, float3 normalWS, float iorRatio)
{
    SceneTransmission result = (SceneTransmission)0;
    result.Distance = -1.0;
#if (LIBE_SHADER_RAY_QUERY || LIBE_SHADER_RAY_DISPATCH) && !LIBE_SHADER_RAY_SURFACE
    if (input.RaySource == 0u)
    {
        return result;
    }
    const ScreenReflectionView view = SceneSurfaceView(input);
    const float3 position = ReflectionPosition(view, input.ScreenUv, input.SurfaceDepth);
    const float3 incident = view.Perspective != 0u ? normalize(position) : view.Forward;
    const float3 normal = NormalizeSurfaceNormal(normalWS);
    if (dot(incident, normal) >= 0.0 || iorRatio <= 0.0)
    {
        return result;
    }
    const float3 direction = refract(incident, normal, iorRatio);
    if (dot(direction, direction) < 1e-8)
    {
        return result;
    }
    const RayDesc ray = {Pass.CameraPosition.xyz + position + direction * kSurfaceRayBias, 0.0,
        direction, kReflectionDistance - kSurfaceRayBias};
    const LayeredRayHit hit = TraceRayLayers(ray, kSecondaryTranslucentRayMask, input.RaySource, input.RayPrimitive);
    result.Radiance = hit.Layers.rgb + (1.0 - hit.Layers.a) * ShadeRayTransmission(hit.Opaque, ray.Origin, direction);
    result.Distance = hit.Opaque.Distance >= 0.0 ? hit.Opaque.Distance + kSurfaceRayBias : -1.0;
    result.Valid = true;
#endif
    return result;
}

SceneReflection SampleSceneReflection(SurfaceInput input, float3 normalWS, float roughness)
{
    SceneReflection result = (SceneReflection)0;
    roughness = saturate(roughness);
    if (input.ReflectionsEnabled == 0u || roughness >= 0.70)
    {
        return result;
    }

    const ScreenReflectionView view = SceneSurfaceView(input);
    const float3 position = ReflectionPosition(view, input.ScreenUv, input.SurfaceDepth);
    const float3 incident = view.Perspective != 0u ? normalize(position) : view.Forward;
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
        // Camera transparency carries the selected method in the light's spare lane.
        // The raster query variant is only selected for ray-traced receivers.
        if (LIBE_SHADER_RAY_SURFACE || Pass.RotationOrLight.w == 2.0)
        {
#if LIBE_SHADER_RAY_SURFACE
            const float3 origin = Pass.RayCameraAndShader.xyz + sample.Origin;
            const RayDesc ray = {origin, 0.0, direction, kReflectionDistance};
#else
            const float3 origin = Pass.CameraPosition.xyz + position + direction * kSurfaceRayBias;
            const RayDesc ray = {origin, 0.0, direction, kReflectionDistance - kSurfaceRayBias};
#endif
            const LayeredRayHit hit = TraceRayLayers(ray, kSecondaryTranslucentRayMask, input.RaySource, input.RayPrimitive);
            result.Radiance += hit.Layers.rgb;
            result.Confidence += hit.Layers.a;
            if (hit.Opaque.Distance >= 0.0)
            {
                const float remaining = 1.0 - hit.Layers.a;
#if LIBE_SHADER_RAY_SURFACE
                result.Radiance += remaining * ShadeRayReflection(hit.Opaque, origin, direction, Pass.RayLight.xyz,
                    Pass.RayRadiance.xyz, (uint(Pass.RayRadiance.w) & 4096u) != 0u);
#else
                result.Radiance += remaining * ShadeRayReflection(hit.Opaque, origin, direction);
#endif
                result.Confidence += remaining;
            }
            continue;
        }
        const float weight = TraceScreenReflection(Geometry, view, sample.Origin, direction, receiver, pixel);
#else
        const float weight = TraceScreenReflection(OpaqueGeometry, view, sample.Origin, direction, receiver, pixel);
#endif
        if (weight > 0.0)
        {
            result.Radiance += weight * OpaqueSceneColor.Load(int3(pixel, 0)).rgb;
        }
        result.Confidence += weight;
    }

    // Normalize only the hits. The surface shader supplies its own environment for the remaining weight.
    result.Radiance /= max(result.Confidence, 1e-8);
    result.Confidence *= (1.0 - smoothstep(0.40, 0.70, roughness)) / float(sample.Count);
    return result;
}
