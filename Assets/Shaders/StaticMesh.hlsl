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
#if LIBE_SHADER_VULKAN && LIBE_SHADER_RAY_DISPATCH
LIBE_BINDING(1, 0) RaytracingAccelerationStructure RayScene : register(t2);
LIBE_BINDING(2, 0) StructuredBuffer<float4> RaySurfaces : register(t3);
#else
LIBE_BINDING(0, 2) RaytracingAccelerationStructure RayScene : register(t2);
LIBE_BINDING(1, 2) StructuredBuffer<float4> RaySurfaces : register(t3);
#endif
#define LIBE_RAY_CONSTANT static const
#include "RayLightingSampling.inc"

struct RayHit
{
    float Distance;
    uint Instance;
    uint Primitive;
    float2 Barycentrics;
};

#if LIBE_SHADER_RAY_DISPATCH
[shader("miss")]
void RayMiss(inout RayHit hit)
{
    hit.Distance = -1.0;
}

[shader("closesthit")]
void RayClosestHit(inout RayHit hit, BuiltInTriangleIntersectionAttributes attributes)
{
    hit.Distance = RayTCurrent();
    hit.Instance = InstanceID();
    hit.Primitive = PrimitiveIndex();
    hit.Barycentrics = attributes.barycentrics;
}
#endif

bool RayIsVisible(float3 origin, float3 direction, float maxDistance)
{
    const RayDesc ray = {origin, 0.0, direction, maxDistance};
#if LIBE_SHADER_RAY_DISPATCH
    RayHit hit = (RayHit)0;
    TraceRay(RayScene, RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH |
        RAY_FLAG_SKIP_CLOSEST_HIT_SHADER, 0xff, 0, 0, 0, ray, hit);
    return hit.Distance < 0.0;
#else
    RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> query;
    query.TraceRayInline(RayScene, RAY_FLAG_NONE, 0xff, ray);
    while (query.Proceed())
    {
        // Opaque triangles are committed by traversal without exposing candidates to the shader.
    }
    return query.CommittedStatus() == COMMITTED_NOTHING;
#endif
}

float2 TraceVisibility(uint2 pixel, float4 surface, float4 clip)
{
    const float3 normal = UnpackNormal(surface.xy);
    const float3 light = Pass.RotationOrLight.xyz;
    const float diffuse = saturate(dot(normal, light));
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
#if LIBE_SHADER_RAY_QUERY && !LIBE_SHADER_RAY_COMPUTE
float2 RayVisibilityPixel(LightingVertexOutput input) : SV_Target0
{
    const uint2 pixel = uint2(input.Position.xy);
    const float4 surface = Geometry.Load(int3(pixel, 0));
    if (surface.w < 0.0 || IsUnlitSurface(surface))
    {
        discard;
    }
    return TraceVisibility(pixel, surface, float4(input.ClipXY, surface.w, 1.0));
}
#endif
#endif

#if !LIBE_SHADER_RAY_DISPATCH && !LIBE_SHADER_RAY_COMPUTE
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

float3 ShadeRayLitSurface(int2 pixel, float4 surface, float4 clip)
{
    const float3 normal = UnpackNormal(surface.xy);
    const float4 world = TransformPosition(clip, Pass.Rows);
    const float2 visibility = FilterRayVisibility(Visibility, Geometry, pixel, Pass.Viewport, surface.w, normal,
        world, Pass.Rows[0], Pass.Rows[1], Pass.Rows[2]);
    const float diffuse = saturate(dot(normal, Pass.RotationOrLight.xyz));
    return UnpackAlbedo(surface.z) * (1.0 - UnpackReflectance(surface.xy).y) *
        (0.25 * visibility.y + diffuse * visibility.x * Pass.InverseScaleOrRadiance.xyz);
}
#endif

#if LIBE_SHADER_RAY_QUERY || LIBE_SHADER_RAY_DISPATCH
RayHit FindReflectionHit(RayDesc ray)
{
    RayHit hit = (RayHit)0;
#if LIBE_SHADER_RAY_DISPATCH
    TraceRay(RayScene, RAY_FLAG_FORCE_OPAQUE, 0xff, 0, 0, 0, ray, hit);
#else
    RayQuery<RAY_FLAG_FORCE_OPAQUE> query;
    query.TraceRayInline(RayScene, RAY_FLAG_NONE, 0xff, ray);
    while (query.Proceed())
    {
        // Keep traversing to the closest committed triangle.
    }
    hit.Distance = -1.0;
    if (query.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
    {
        hit.Distance = query.CommittedRayT();
        hit.Instance = query.CommittedInstanceIndex();
        hit.Primitive = query.CommittedPrimitiveIndex();
        hit.Barycentrics = query.CommittedTriangleBarycentrics();
    }
#endif
    return hit;
}

float3 SampleRayReflection(float3 origin, float3 direction)
{
    const RayDesc ray = {origin, 0.0, direction, kReflectionDistance};
    const RayHit intersection = FindReflectionHit(ray);
    if (intersection.Distance < 0.0)
    {
        return ReflectionSky(direction);
    }

    const uint header = intersection.Instance * 4u;
    const float4 base = RaySurfaces[header];
    const float4 rowX = RaySurfaces[header + 1u];
    const uint firstVertex = uint(rowX.w) + intersection.Primitive * 3u;
    const float2 bary = intersection.Barycentrics;
    const float3 localNormal = RaySurfaces[firstVertex].xyz * (1.0 - bary.x - bary.y) +
        RaySurfaces[firstVertex + 1u].xyz * bary.x + RaySurfaces[firstVertex + 2u].xyz * bary.y;
    float3 normal = float3(dot(rowX.xyz, localNormal),
        dot(RaySurfaces[header + 2u].xyz, localNormal), dot(RaySurfaces[header + 3u].xyz, localNormal));
    normal *= rsqrt(max(dot(normal, normal), 1e-20));
    float3 albedo = base.xyz;
    float metallic = saturate(base.w);
    bool isUnlit = base.w < 0.0;

    const float3 hit = origin + direction * intersection.Distance;
    const ProjectedReflectionPoint projected = ProjectReflectionPoint(hit);
    const float2 viewEnd = Pass.Viewport.xy + Pass.Viewport.zw;
    if (projected.ViewDepth > 0.0 && all(projected.Pixel >= Pass.Viewport.xy) && all(projected.Pixel < viewEnd))
    {
        const int2 pixel = int2(projected.Pixel);
        const float4 visible = Geometry.Load(int3(pixel, 0));
        if (visible.w >= 0.0 &&
            abs(ViewDepthFromDeviceDepth(visible.w) - projected.ViewDepth) <= 0.004 * projected.ViewDepth + 0.005)
        {
            isUnlit = IsUnlitSurface(visible);
            albedo = UnpackAlbedo(visible.z);
            metallic = UnpackReflectance(visible.xy).y;
            normal = UnpackNormal(visible.xy);
        }
    }

    if (isUnlit)
    {
        return albedo;
    }

    float diffuse = saturate(dot(normal, Pass.RotationOrLight.xyz));
    if (diffuse > 0.0 && any(Pass.InverseScaleOrRadiance.xyz > 0.0))
    {
        diffuse *= RayIsVisible(hit + normal * kSurfaceRayBias, Pass.RotationOrLight.xyz, 1e20) ? 1.0 : 0.0;
    }
    return albedo * (1.0 - metallic) * (0.25 + diffuse * Pass.InverseScaleOrRadiance.xyz);
}

float3 TraceReflection(float4 surface, float4 clip)
{
    const ReflectionSample reflection = PrepareReflection(surface, clip);
    float3 radiance = 0.0;
    for (uint sample = 0; sample < reflection.Count; ++sample)
    {
        radiance += SampleRayReflection(reflection.Origin, ReflectionDirection(reflection, sample));
    }
    radiance /= float(max(reflection.Count, 1u));
    return ComposeReflection(reflection, radiance);
}
#endif

#if LIBE_SHADER_RAY_DISPATCH || LIBE_SHADER_RAY_COMPUTE
LIBE_BINDING(3, 0) RWTexture2D<float4> VisibilityOutput : register(u0);
LIBE_BINDING(4, 0) RWTexture2D<float4> ReflectionOutput : register(u1);

void WriteRayEffects(uint2 localPixel)
{
    const uint2 pixel = uint2(Pass.Viewport.xy) + localPixel;
    const float4 surface = Geometry.Load(int3(pixel, 0));
    if (surface.w < 0.0 || IsUnlitSurface(surface))
    {
        return;
    }

    const float2 clipXY = ((float2(localPixel) + 0.5) / Pass.Viewport.zw) * float2(2.0, -2.0) + float2(-1.0, 1.0);
    const float4 clip = float4(clipXY, surface.w, 1.0);
    VisibilityOutput[pixel] = float4(TraceVisibility(pixel, surface, clip), 0.0, 0.0);
    ReflectionOutput[pixel] = float4(TraceReflection(surface, clip), 0.0);
}
#if LIBE_SHADER_RAY_DISPATCH
[shader("raygeneration")]
void DeferredRayGen()
{
    const uint2 dispatchOffset = uint2(0, uint(Pass.CameraPosition.w));
    WriteRayEffects(DispatchRaysIndex().xy + dispatchOffset);
}
#else
[numthreads(8, 8, 1)]
void DeferredRayCompute(uint3 threadId : SV_DispatchThreadID)
{
    if (all(threadId.xy < uint2(Pass.Viewport.zw)))
    {
        WriteRayEffects(threadId.xy);
    }
}
#endif
#endif

#if !LIBE_SHADER_RAY_DISPATCH && !LIBE_SHADER_RAY_COMPUTE
#if LIBE_SHADER_RAY_QUERY
float4 RayLightingPixel(LightingVertexOutput input) : SV_Target0
#else
LIBE_BINDING(0, 2) Texture2D<float4> RayReflections : register(t4);

float4 DispatchLightingPixel(LightingVertexOutput input) : SV_Target0
#endif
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
#if LIBE_SHADER_RAY_QUERY
    const float3 reflection = TraceReflection(surface, clip);
#else
    const float3 reflection = RayReflections.Load(int3(pixel, 0)).rgb;
#endif
    return float4(base + reflection, 1.0);
}
#endif
