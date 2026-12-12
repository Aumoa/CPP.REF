#pragma once
#include "ShaderPlatform.hlsli"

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
