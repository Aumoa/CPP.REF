#include "ShaderPlatform.hlsli"
#include "GBuffer.inc"
#include "SurfaceTypes.hlsli"

struct PassConstants
{
    float4 Rows[4];
    float4 RotationOrLight;
    float4 InverseScaleOrRadiance;
    float4 Viewport;
    float4 CameraPosition;
};

LIBE_PUSH_CONSTANT(PassConstants, Pass, 0);

float4 TransformPosition(float4 position, float4 rows[4])
{
    return position.x * rows[0] + position.y * rows[1] + position.z * rows[2] + position.w * rows[3];
}

#if !LIBE_SHADER_RAY_DISPATCH && !LIBE_SHADER_RAY_COMPUTE
VertexOutput VertexMain(float3 position : POSITION, float3 color : COLOR, float3 normal : NORMAL)
{
    const float3 scaledNormal = normal * Pass.InverseScaleOrRadiance.xyz;
    const float3 twiceCross = 2.0 * cross(Pass.RotationOrLight.xyz, scaledNormal);
    VertexOutput output =
    {
        TransformPosition(float4(position, 1.0), Pass.Rows),
        color,
        scaledNormal + Pass.RotationOrLight.w * twiceCross + cross(Pass.RotationOrLight.xyz, twiceCross),
    };
    return output;
}

float4 PixelMain(VertexOutput input) : SV_Target0
{
    return PackSurface(input.Normal, input.Color, input.Position.z,
        DecodeReflectance(uint(Pass.InverseScaleOrRadiance.w)));
}

struct LightingVertexOutput
{
    float4 Position : SV_Position;
    float2 ClipXY : TEXCOORD0;
};

LightingVertexOutput LightingVertex(uint vertexId : SV_VertexID)
{
    const float2 position = float2(vertexId == 1 ? 3.0 : -1.0, vertexId == 2 ? 3.0 : -1.0);
    LightingVertexOutput output =
    {
        float4(position, 0.0, 1.0),
        position,
    };
    return output;
}

#endif

#if LIBE_SHADER_VULKAN && LIBE_SHADER_RAY_DISPATCH
LIBE_BINDING(0, 0) Texture2D<float4> Geometry : register(t1);
#else
LIBE_BINDING(0, 1) Texture2D<float4> Geometry : register(t1);
#endif
#include "Reflections.inc"

#if !LIBE_SHADER_RAY_DISPATCH && !LIBE_SHADER_RAY_COMPUTE
float4 LightingPixel(LightingVertexOutput input) : SV_Target0
{
    const float4 surface = Geometry.Load(int3(int2(input.Position.xy), 0));
    if (surface.w < 0.0)
    {
        discard;
    }
    const float3 albedo = UnpackAlbedo(surface.z);
    if (IsUnlitSurface(surface))
    {
        return float4(albedo, 1.0);
    }

    const float diffuse = saturate(dot(UnpackNormal(surface.xy), Pass.RotationOrLight.xyz));
    const float3 base = albedo * (1.0 - UnpackReflectance(surface.xy).y) *
        (0.25 + diffuse * Pass.InverseScaleOrRadiance.xyz);
    const ReflectionSample reflection = PrepareReflection(surface, float4(input.ClipXY, surface.w, 1.0));
    if (!any(reflection.Weight > 0.0))
    {
        return float4(base, 1.0);
    }
    const float3 skyDirection = lerp(reflection.Direction, reflection.Normal, reflection.Roughness * reflection.Roughness);
    return float4(base + reflection.Weight * ReflectionSky(skyDirection), 1.0);
}

#endif

#if LIBE_SHADER_RAY_QUERY || LIBE_SHADER_RAY_DISPATCH
#include "RayScene.inc"

#include "RayVisibility.inc"
#if LIBE_SHADER_RAY_QUERY && !LIBE_SHADER_RAY_COMPUTE
float2 RayShadowPixel(LightingVertexOutput input) : SV_Target0
{
    const uint2 pixel = uint2(input.Position.xy);
    const float4 surface = Geometry.Load(int3(pixel, 0));
    if (surface.w < 0.0 || IsUnlitSurface(surface))
    {
        discard;
    }
    return TraceShadow(pixel, surface, float4(input.ClipXY, surface.w, 1.0)).xx;
}

float2 RayAmbientOcclusionPixel(LightingVertexOutput input) : SV_Target0
{
    const uint2 pixel = uint2(input.Position.xy);
    const float4 surface = Geometry.Load(int3(pixel, 0));
    if (surface.w < 0.0 || IsUnlitSurface(surface))
    {
        discard;
    }
    return TraceAmbientOcclusion(pixel, surface, float4(input.ClipXY, surface.w, 1.0)).xx;
}
#endif
#endif

#if !LIBE_SHADER_RAY_DISPATCH && !LIBE_SHADER_RAY_COMPUTE
LIBE_BINDING(0, 0) Texture2D<float2> Visibility : register(t0);
LIBE_BINDING(0, 3) Texture2D<float2> AmbientOcclusion : register(t5);
typedef Texture2D<float2> VisibilityTexture;
typedef Texture2D<float4> GeometryTexture;
float2 ReadVisibility(VisibilityTexture texture, VisibilityTexture ambient, int2 pixel)
{
    return float2(texture.Load(int3(pixel, 0)).x, ambient.Load(int3(pixel, 0)).x);
}
float4 ReadGeometry(GeometryTexture texture, int2 pixel)
{
    return texture.Load(int3(pixel, 0));
}

#include "RayVisibilityFilter.inc"

float3 ShadeRayLitSurface(int2 pixel, float4 surface, float4 clip)
{
    const float3 normal = UnpackNormal(surface.xy);
    const float4 world = TransformPosition(clip, Pass.Rows);
    const float2 visibility = FilterRayVisibility(Visibility, AmbientOcclusion, Geometry, pixel, Pass.Viewport, surface.w, normal,
        world, Pass.Rows[0], Pass.Rows[1], Pass.Rows[2]);
    const float diffuse = saturate(dot(normal, Pass.RotationOrLight.xyz));
    return UnpackAlbedo(surface.z) * (1.0 - UnpackReflectance(surface.xy).y) *
        (0.25 * visibility.y + diffuse * visibility.x * Pass.InverseScaleOrRadiance.xyz);
}
#endif

#if LIBE_SHADER_RAY_QUERY || LIBE_SHADER_RAY_DISPATCH
#include "RayReflections.inc"
#endif

#if LIBE_SHADER_RAY_QUERY && !LIBE_SHADER_RAY_COMPUTE
float4 RayReflectionPixel(LightingVertexOutput input) : SV_Target0
{
    const float4 surface = Geometry.Load(int3(int2(input.Position.xy), 0));
    if (surface.w < 0.0 || IsUnlitSurface(surface))
    {
        discard;
    }
    return float4(TraceReflection(surface, float4(input.ClipXY, surface.w, 1.0)), 0.0);
}
#endif

#if LIBE_SHADER_RAY_DISPATCH || LIBE_SHADER_RAY_COMPUTE
LIBE_BINDING(3, 0) RWTexture2D<float4> RayOutput : register(u0);

void WriteRayEffect(uint2 localPixel, uint effect)
{
    const uint2 pixel = uint2(Pass.Viewport.xy) + localPixel;
    const float4 surface = Geometry.Load(int3(pixel, 0));
    float4 result = 0.0;
    if (surface.w >= 0.0 && !IsUnlitSurface(surface))
    {
        const float2 clipXY = ((float2(localPixel) + 0.5) / Pass.Viewport.zw) * float2(2.0, -2.0) + float2(-1.0, 1.0);
        const float4 clip = float4(clipXY, surface.w, 1.0);
        if (effect == 0)
        {
            result.xy = TraceShadow(pixel, surface, clip).xx;
        }
        else if (effect == 1)
        {
            result.xy = TraceAmbientOcclusion(pixel, surface, clip).xx;
        }
        else
        {
            result.rgb = TraceReflection(surface, clip);
        }
    }
    RayOutput[pixel] = result;
}
#if LIBE_SHADER_RAY_DISPATCH
[shader("raygeneration")]
void ShadowRayGen()
{
    WriteRayEffect(DispatchRaysIndex().xy + uint2(0, uint(Pass.CameraPosition.w)), 0);
}

[shader("raygeneration")]
void AmbientOcclusionRayGen()
{
    WriteRayEffect(DispatchRaysIndex().xy + uint2(0, uint(Pass.CameraPosition.w)), 1);
}

[shader("raygeneration")]
void ReflectionRayGen()
{
    WriteRayEffect(DispatchRaysIndex().xy + uint2(0, uint(Pass.CameraPosition.w)), 2);
}
#else
[numthreads(8, 8, 1)]
void ShadowCompute(uint3 threadId : SV_DispatchThreadID)
{
    if (all(threadId.xy < uint2(Pass.Viewport.zw)))
    {
        WriteRayEffect(threadId.xy, 0);
    }
}

[numthreads(8, 8, 1)]
void AmbientOcclusionCompute(uint3 threadId : SV_DispatchThreadID)
{
    if (all(threadId.xy < uint2(Pass.Viewport.zw)))
    {
        WriteRayEffect(threadId.xy, 1);
    }
}

[numthreads(8, 8, 1)]
void ReflectionCompute(uint3 threadId : SV_DispatchThreadID)
{
    if (all(threadId.xy < uint2(Pass.Viewport.zw)))
    {
        WriteRayEffect(threadId.xy, 2);
    }
}
#endif
#endif

#if !LIBE_SHADER_RAY_DISPATCH && !LIBE_SHADER_RAY_COMPUTE
LIBE_BINDING(0, 2) Texture2D<float4> RayReflections : register(t4);

float4 CompositePixel(LightingVertexOutput input) : SV_Target0
{
    const int2 pixel = int2(input.Position.xy);
    const float4 surface = ReadGeometry(Geometry, pixel);
    if (surface.w < 0.0)
    {
        discard;
    }
    if (IsUnlitSurface(surface))
    {
        return float4(UnpackAlbedo(surface.z), 1.0);
    }

    const float4 clip = float4(input.ClipXY, surface.w, 1.0);
    const float3 base = ShadeRayLitSurface(pixel, surface, clip);
    const float3 reflection = RayReflections.Load(int3(pixel, 0)).rgb;
    return float4(base + reflection, 1.0);
}
#endif
