#include "ShaderPlatform.hlsli"
#include "GBuffer.inc"
#include "SurfaceTypes.hlsli"

struct PassConstants
{
    float4 Rows[4];
    float4 RotationOrLight;
    float4 InverseScaleOrRadiance;
    float4 Viewport;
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
    if (IsUnlitSurface(surface))
    {
        return float4(UnpackAlbedo(surface.z), 1.0);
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
#include "RayLightingSampling.inc"

bool RayIsVisible(float3 origin, float3 direction, float maxDistance)
{
    const RayDesc ray = {origin, 0.0, direction, maxDistance};
    RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> query;
    query.TraceRayInline(RayScene, RAY_FLAG_NONE, 0xff, ray);
    while (query.Proceed())
    {
        // Opaque triangles are committed by traversal without exposing candidates to the shader.
    }
    return query.CommittedStatus() == COMMITTED_NOTHING;
}

float2 RayVisibilityPixel(LightingVertexOutput input) : SV_Target0
{
    const uint2 pixel = uint2(input.Position.xy);
    const float4 surface = Geometry.Load(int3(pixel, 0));
    if (surface.w < 0.0 || IsUnlitSurface(surface))
    {
        discard;
    }

    const float3 normal = UnpackNormal(surface.xy);
    const float3 light = Pass.RotationOrLight.xyz;
    const float diffuse = saturate(dot(normal, light));
    const float4 clip = float4(input.ClipXY, surface.w, 1.0);
    const float4 world = TransformPosition(clip, Pass.Rows);
    const float3 origin = world.xyz / world.w + normal * kSurfaceRayBias;

    float ambient = 1.0;
    if (dot(normal, normal) > 0.0)
    {
        const float2 rotation = RaySampleRotation(pixel, 0xda3e39cbu);
        const float3 tangent = RayTangent(normal);
        const float3 bitangent = cross(normal, tangent);
        uint visible = 0;
        for (uint i = 0; i < kAmbientRayCount; ++i)
        {
            const float3 sample = kAmbientHemisphere[i];
            const float2 xy = RotateRaySample(sample.xy, rotation);
            const float3 direction = xy.x * tangent + xy.y * bitangent + sample.z * normal;
            visible += RayIsVisible(origin, direction, kAmbientRayRadius) ? 1u : 0u;
        }
        ambient = AmbientVisibility(visible);
    }

    float visibility = 1.0;
    if (diffuse > 0.0 && any(Pass.InverseScaleOrRadiance.xyz > 0.0))
    {
        const float2 rotation = RaySampleRotation(pixel, 0xc13fa9a9u);
        const float3 tangent = RayTangent(light) * Pass.RotationOrLight.w;
        const float3 bitangent = cross(light, tangent);
        uint visible = 0;
        for (uint i = 0; i < kShadowRayCount; ++i)
        {
            const float2 sample = RotateRaySample(kShadowRayDisk[i], rotation);
            const float3 direction = normalize(light + sample.x * tangent + sample.y * bitangent);
            visible += RayIsVisible(origin, direction, 1e20) ? 1u : 0u;
        }
        visibility = float(visible) / float(kShadowRayCount);
    }
    return float2(visibility, ambient);
}
#endif

LIBE_BINDING(0, 0) Texture2D<float2> Visibility : register(t0);
typedef Texture2D<float2> VisibilityTexture;
typedef Texture2D<float4> GeometryTexture;
float2 ReadVisibility(VisibilityTexture texture, int2 pixel)
{
    return texture.Load(int3(pixel, 0));
}
float4 ReadGeometry(GeometryTexture texture, int2 pixel)
{
    return texture.Load(int3(pixel, 0));
}

#include "RayVisibilityFilter.inc"

float4 RayLightingPixel(LightingVertexOutput input) : SV_Target0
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

    const float3 normal = UnpackNormal(surface.xy);
    const float4 world = TransformPosition(float4(input.ClipXY, surface.w, 1.0), Pass.Rows);
    const float2 visibility = FilterRayVisibility(Visibility, Geometry, pixel, Pass.Viewport, surface.w, normal,
        world, Pass.Rows[0], Pass.Rows[1], Pass.Rows[2]);
    const float diffuse = saturate(dot(normal, Pass.RotationOrLight.xyz));
    return float4(UnpackAlbedo(surface.z) * (0.25 * visibility.y +
        diffuse * visibility.x * Pass.InverseScaleOrRadiance.xyz), 1.0);
}
