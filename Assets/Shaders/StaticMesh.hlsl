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

struct DepthMapConstants
{
    float4 Rows[4];
};

LIBE_BINDING(2, 0) ConstantBuffer<DepthMapConstants> DepthMap : register(b1);
LIBE_BINDING(0, 0) Texture2D<float> ShadowDepth : register(t0);
LIBE_BINDING(0, 1) Texture2D<float4> Geometry : register(t1);
LIBE_BINDING(0, 2) Texture2D<float2> DepthHierarchy : register(t4);
LIBE_BINDING(0, 0) Texture2D<float4> SceneColor : register(t5);

float2 DepthHierarchyPixel(LightingVertexOutput input) : SV_Target0
{
    uint width;
    uint height;
    Geometry.GetDimensions(width, height);
    const int2 extent = int2(width, height);
    const int fineWidth = (extent.x + 3) / 4;
    const int2 pixel = int2(input.Position.xy);
    const bool coarse = pixel.x >= fineWidth;
    const int tileSize = coarse ? 16 : 4;
    const int2 origin = (pixel - int2(coarse ? fineWidth : 0, 0)) * tileSize;
    const int2 end = min(origin + tileSize, extent);

    float2 bounds = float2(1.0, -1.0);
    for (int y = origin.y; y < end.y; ++y)
    {
        for (int x = origin.x; x < end.x; ++x)
        {
            const float depth = Geometry.Load(int3(x, y, 0)).w;
            bounds.x = min(bounds.x, depth >= 0.0 ? depth : 1.0);
            bounds.y = max(bounds.y, depth);
        }
    }
    return bounds;
}

typedef Texture2D<float> ShadowMapTexture;

float ReadShadowDepth(ShadowMapTexture map, int2 texel)
{
    return map.Load(int3(texel, 0));
}

#include "ShadowFiltering.inc"

float ScreenSpaceAmbientVisibility(int2 pixel, float4 clip, float3 normal)
{
    static const float kSsaoRadius = 1.0;
    static const float kSsaoSurfaceBias = 0.01;
    static const float kSsaoMaxRadiusPixels = 64.0;
    static const uint kSsaoSampleCount = 12;
    static const float2 kSsaoDisk[kSsaoSampleCount] =
    {
        float2(0.0, 0.30),
        float2(0.26, 0.15),
        float2(0.26, -0.15),
        float2(0.0, -0.30),
        float2(-0.26, -0.15),
        float2(-0.26, 0.15),
        float2(0.72, 0.0),
        float2(0.36, -0.62),
        float2(-0.36, -0.62),
        float2(-0.72, 0.0),
        float2(-0.36, 0.62),
        float2(0.36, 0.62),
    };

    if (dot(normal, normal) == 0.0)
    {
        return 1.0;
    }

    const int2 viewMin = int2(Pass.Viewport.xy);
    const int2 viewEnd = viewMin + int2(Pass.Viewport.zw);
    const float4 world = TransformPosition(clip, Pass.Rows);
    const float3 position = world.xyz / world.w;
    const float4 stepX = Pass.Rows[0] * (2.0 / Pass.Viewport.z);
    const float4 stepY = Pass.Rows[1] * (-2.0 / Pass.Viewport.w);
    // At fixed depth, one pixel spans the inverse projection step divided by homogeneous W.
    const float worldStep = max(length(stepX.xyz), length(stepY.xyz));
    const float radiusPixels = min(kSsaoRadius * world.w / worldStep, kSsaoMaxRadiusPixels);
    if (radiusPixels < 2.0)
    {
        return 1.0;
    }

    float occlusion = 0.0;
    for (uint i = 0; i < kSsaoSampleCount; ++i)
    {
        const int2 offset = int2(round(kSsaoDisk[i] * radiusPixels));
        const int2 tap = pixel + offset;
        if (all(offset == 0) || any(tap < viewMin) || any(tap >= viewEnd))
        {
            continue;
        }

        const float depth = Geometry.Load(int3(tap, 0)).w;
        if (depth < 0.0)
        {
            continue;
        }

        const float4 neighbor = world + stepX * float(offset.x) + stepY * float(offset.y) +
            Pass.Rows[2] * (depth - clip.z);
        const float3 delta = neighbor.xyz / neighbor.w - position;
        const float distanceSquared = dot(delta, delta);
        const float angle = saturate((dot(normal, delta) - kSsaoSurfaceBias) * rsqrt(max(distanceSquared, 1e-6)));
        const float rangeWeight = saturate(1.0 - distanceSquared / (kSsaoRadius * kSsaoRadius));
        occlusion += angle * rangeWeight;
    }

    return 1.0 - 0.8 * saturate(occlusion * (3.0 / float(kSsaoSampleCount)));
}

float3 ShadeRasterSurface(int2 pixel, float4 clip, float4 surface, float3 coordinate, float2 gradient)
{
    const float3 albedo = UnpackAlbedo(surface.z);
    if (IsUnlitSurface(surface))
    {
        return albedo;
    }

    const float3 normal = UnpackNormal(surface.xy);
    const float diffuse = saturate(dot(normal, Pass.RotationOrLight.xyz));
    float visibility = 1.0;
    if (diffuse > 0.0 && any(Pass.InverseScaleOrRadiance.xyz > 0.0))
    {
        uint width;
        uint height;
        ShadowDepth.GetDimensions(width, height);
        const float2 spread = float2(Pass.RotationOrLight.w, Pass.InverseScaleOrRadiance.w);
        visibility = ShadowVisibility(ShadowDepth, int2(width, height), coordinate, gradient, spread, diffuse);
    }
    const float ambient = 0.25 * ScreenSpaceAmbientVisibility(pixel, clip, normal);
    return albedo * (1.0 - UnpackReflectance(surface.xy).y) *
        (ambient + diffuse * visibility * Pass.InverseScaleOrRadiance.xyz);
}

float4 SceneColorPixel(LightingVertexOutput input) : SV_Target0
{
    const int2 pixel = int2(input.Position.xy);
    const float4 surface = Geometry.Load(int3(pixel, 0));
    const float4 clip = float4(input.ClipXY, saturate(surface.w), 1.0);
    const float3 coordinate = GetShadowCoordinate(TransformPosition(clip, DepthMap.Rows));
    const float2 gradient = GetReceiverDepthGradient(ddx(coordinate), ddy(coordinate));
    if (surface.w < 0.0)
    {
        discard;
    }

    return float4(ShadeRasterSurface(pixel, clip, surface, coordinate, gradient), 1.0);
}

#include "Reflections.inc"

float3 SampleScreenReflection(float3 origin, float3 direction, int2 receiver)
{
    int2 hitPixel;
    const float confidence = TraceScreenReflection(origin, direction, receiver, hitPixel);
    if (confidence == 0.0)
    {
        return ReflectionSky(direction);
    }

    const float3 radiance = SceneColor.Load(int3(hitPixel, 0)).rgb;
    if (confidence >= 1.0)
    {
        return radiance;
    }
    return lerp(ReflectionSky(direction), radiance, confidence);
}

float4 LightingPixel(LightingVertexOutput input) : SV_Target0
{
    const int2 pixel = int2(input.Position.xy);
    const float4 surface = Geometry.Load(int3(pixel, 0));
    if (surface.w < 0.0)
    {
        discard;
    }

    const float4 clip = float4(input.ClipXY, surface.w, 1.0);
    const float3 base = SceneColor.Load(int3(pixel, 0)).rgb;
    const ReflectionSample reflection = PrepareReflection(surface, clip);
    float3 radiance = 0.0;
    for (uint sample = 0; sample < reflection.Count; ++sample)
    {
        radiance += SampleScreenReflection(reflection.Origin, ReflectionDirection(reflection, sample), pixel);
    }
    radiance /= float(max(reflection.Count, 1u));
    return float4(base + ComposeReflection(reflection, radiance), 1.0);
}

#if LIBE_SHADER_RAY_QUERY
LIBE_BINDING(0, 2) RaytracingAccelerationStructure RayScene : register(t2);
LIBE_BINDING(1, 2) StructuredBuffer<float4> RaySurfaces : register(t3);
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

#if LIBE_SHADER_RAY_QUERY
float3 SampleRayReflection(float3 origin, float3 direction)
{
    const RayDesc ray = {origin, 0.0, direction, kReflectionDistance};
    RayQuery<RAY_FLAG_FORCE_OPAQUE> query;
    query.TraceRayInline(RayScene, RAY_FLAG_NONE, 0xff, ray);
    while (query.Proceed())
    {
        // Keep traversing to the closest committed triangle.
    }
    if (query.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
    {
        return ReflectionSky(direction);
    }

    const uint header = query.CommittedInstanceIndex() * 4u;
    const float4 base = RaySurfaces[header];
    const float4 rowX = RaySurfaces[header + 1u];
    const uint firstVertex = uint(rowX.w) + query.CommittedPrimitiveIndex() * 3u;
    const float2 bary = query.CommittedTriangleBarycentrics();
    const float3 localNormal = RaySurfaces[firstVertex].xyz * (1.0 - bary.x - bary.y) +
        RaySurfaces[firstVertex + 1u].xyz * bary.x + RaySurfaces[firstVertex + 2u].xyz * bary.y;
    float3 normal = float3(dot(rowX.xyz, localNormal),
        dot(RaySurfaces[header + 2u].xyz, localNormal), dot(RaySurfaces[header + 3u].xyz, localNormal));
    normal *= rsqrt(max(dot(normal, normal), 1e-20));
    float3 albedo = base.xyz;
    float metallic = saturate(base.w);
    bool isUnlit = base.w < 0.0;

    const float3 hit = origin + direction * query.CommittedRayT();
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
    const float3 base = UnpackAlbedo(surface.z) * (1.0 - UnpackReflectance(surface.xy).y) *
        (0.25 * visibility.y + diffuse * visibility.x * Pass.InverseScaleOrRadiance.xyz);
    const ReflectionSample reflection = PrepareReflection(surface, float4(input.ClipXY, surface.w, 1.0));
    float3 radiance = 0.0;
    for (uint sample = 0; sample < reflection.Count; ++sample)
    {
        radiance += SampleRayReflection(reflection.Origin, ReflectionDirection(reflection, sample));
    }
    radiance /= float(max(reflection.Count, 1u));
    return float4(base + ComposeReflection(reflection, radiance), 1.0);
}
#endif
