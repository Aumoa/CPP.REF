#include "ShaderPlatform.hlsli"
#include "GBuffer.inc"

struct PassConstants
{
    float4 Rows[4];
    float4 RotationOrLight;
    float4 InverseScaleOrRadiance;
};

LIBE_PUSH_CONSTANT(PassConstants, Pass, 0);

float4 TransformPosition(float4 position, float4 rows[4])
{
    return position.x * rows[0] + position.y * rows[1] + position.z * rows[2] + position.w * rows[3];
}

float4 DepthVertex(float3 position : POSITION) : SV_Position
{
    return TransformPosition(float4(position, 1.0), Pass.Rows);
}

struct VertexOutput
{
    float4 Position : SV_Position;
    float3 Color : COLOR;
    float3 Normal : NORMAL;
};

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
    return PackSurface(input.Normal, input.Color, input.Position.z);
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

struct DepthMapConstants
{
    float4 Rows[4];
};

LIBE_BINDING(2, 0) ConstantBuffer<DepthMapConstants> DepthMap : register(b1);
LIBE_BINDING(0, 0) Texture2D<float> ShadowDepth : register(t0);
LIBE_BINDING(0, 1) Texture2D<float4> Geometry : register(t1);

typedef Texture2D<float> ShadowMapTexture;

float ReadShadowDepth(ShadowMapTexture map, int2 texel)
{
    return map.Load(int3(texel, 0));
}

#include "ShadowFiltering.inc"

float4 LightingPixel(LightingVertexOutput input) : SV_Target0
{
    const float4 surface = Geometry.Load(int3(int2(input.Position.xy), 0));
    const float4 clip = float4(input.ClipXY, saturate(surface.w), 1.0);
    const float3 coordinate = GetShadowCoordinate(TransformPosition(clip, DepthMap.Rows));
    const float2 gradient = GetReceiverDepthGradient(ddx(coordinate), ddy(coordinate));
    if (surface.w < 0.0)
    {
        discard;
    }

    const float diffuse = saturate(dot(UnpackNormal(surface.xy), Pass.RotationOrLight.xyz));
    float visibility = 1.0;
    if (diffuse > 0.0 && any(Pass.InverseScaleOrRadiance.xyz > 0.0))
    {
        uint width;
        uint height;
        ShadowDepth.GetDimensions(width, height);
        const float2 spread = float2(Pass.RotationOrLight.w, Pass.InverseScaleOrRadiance.w);
        visibility = ShadowVisibility(ShadowDepth, int2(width, height), coordinate, gradient, spread, diffuse);
    }
    return float4(UnpackAlbedo(surface.z) * (0.25 + diffuse * visibility * Pass.InverseScaleOrRadiance.xyz), 1.0);
}

#if LIBE_SHADER_RAY_QUERY
LIBE_BINDING(0, 2) RaytracingAccelerationStructure RayScene : register(t2);
#define LIBE_RAY_CONSTANT static const
#include "RayShadowSampling.inc"

float4 RayLightingPixel(LightingVertexOutput input) : SV_Target0
{
    const float4 surface = Geometry.Load(int3(int2(input.Position.xy), 0));
    if (surface.w < 0.0)
    {
        discard;
    }

    const float3 normal = UnpackNormal(surface.xy);
    const float3 light = Pass.RotationOrLight.xyz;
    const float diffuse = saturate(dot(normal, light));
    float visibility = 1.0;
    if (diffuse > 0.0 && any(Pass.InverseScaleOrRadiance.xyz > 0.0))
    {
        const float4 clip = float4(input.ClipXY, surface.w, 1.0);
        const float4 world = TransformPosition(clip, Pass.Rows);
        const float3 position = world.xyz / world.w;
        const float3 up = abs(light.y) < 0.95 ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
        const float3 tangent = normalize(cross(up, light)) * Pass.RotationOrLight.w;
        const float3 bitangent = cross(light, tangent);
        uint visible = 0;
        for (uint i = 0; i < kShadowRayCount; ++i)
        {
            RayDesc ray;
            ray.Origin = position + normal * 0.001;
            ray.Direction = normalize(light + tangent * kShadowRayDisk[i].x + bitangent * kShadowRayDisk[i].y);
            ray.TMin = 0.0;
            ray.TMax = 1e20;
            RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> query;
            query.TraceRayInline(RayScene, RAY_FLAG_NONE, 0xff, ray);
            query.Proceed();
            visible += query.CommittedStatus() == COMMITTED_NOTHING ? 1u : 0u;
        }
        visibility = float(visible) / float(kShadowRayCount);
    }
    return float4(UnpackAlbedo(surface.z) * (0.25 + diffuse * visibility * Pass.InverseScaleOrRadiance.xyz), 1.0);
}
#endif
