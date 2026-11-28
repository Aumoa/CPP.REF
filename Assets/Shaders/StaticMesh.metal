#include <metal_stdlib>
#include <metal_raytracing>
using namespace metal;
#include "GBuffer.inc"

struct PassConstants
{
    float4 Rows[4];
    float4 RotationOrLight;
    float4 InverseScaleOrRadiance;
};

float4 TransformPosition(float4 position, constant float4* rows)
{
    return position.x * rows[0] + position.y * rows[1] + position.z * rows[2] + position.w * rows[3];
}

struct DepthVertexInput
{
    float3 Position [[attribute(0)]];
};

vertex float4 DepthVertex(DepthVertexInput input [[stage_in]], constant PassConstants& pass [[buffer(1)]])
{
    return TransformPosition(float4(input.Position, 1.0), pass.Rows);
}

struct VertexInput
{
    float3 Position [[attribute(0)]];
    float3 Color [[attribute(1)]];
    float3 Normal [[attribute(2)]];
};

struct VertexOutput
{
    float4 Position [[position]];
    float3 Color;
    float3 Normal;
};

vertex VertexOutput VertexMain(VertexInput input [[stage_in]], constant PassConstants& pass [[buffer(1)]])
{
    const float3 scaledNormal = input.Normal * pass.InverseScaleOrRadiance.xyz;
    const float3 twiceCross = 2.0 * cross(pass.RotationOrLight.xyz, scaledNormal);
    return
    {
        TransformPosition(float4(input.Position, 1.0), pass.Rows),
        input.Color,
        scaledNormal + pass.RotationOrLight.w * twiceCross + cross(pass.RotationOrLight.xyz, twiceCross),
    };
}

fragment float4 PixelMain(VertexOutput input [[stage_in]])
{
    return PackSurface(input.Normal, input.Color, input.Position.z);
}

struct LightingVertexOutput
{
    float4 Position [[position]];
    float2 ClipXY;
};

vertex LightingVertexOutput LightingVertex(uint vertexId [[vertex_id]])
{
    const float2 position = float2(vertexId == 1 ? 3.0 : -1.0, vertexId == 2 ? 3.0 : -1.0);
    return
    {
        float4(position, 0.0, 1.0),
        position,
    };
}

struct DepthMapConstants
{
    float4 Rows[4];
};

using ShadowMapTexture = depth2d<float, access::read>;

float ReadShadowDepth(ShadowMapTexture map, int2 texel)
{
    return map.read(uint2(texel));
}

#include "ShadowFiltering.inc"

fragment float4 LightingPixel(LightingVertexOutput input [[stage_in]], constant PassConstants& pass [[buffer(1)]],
    constant DepthMapConstants& depthMap [[buffer(2)]], ShadowMapTexture shadowDepth [[texture(0)]],
    texture2d<float, access::read> geometry [[texture(1)]])
{
    const float4 surface = geometry.read(uint2(input.Position.xy));
    const float4 clip = float4(input.ClipXY, saturate(surface.w), 1.0);
    const float3 coordinate = GetShadowCoordinate(TransformPosition(clip, depthMap.Rows));
    const float2 gradient = GetReceiverDepthGradient(dfdx(coordinate), dfdy(coordinate));
    if (surface.w < 0.0)
    {
        discard_fragment();
    }

    const float diffuse = saturate(dot(UnpackNormal(surface.xy), pass.RotationOrLight.xyz));
    float visibility = 1.0;
    if (diffuse > 0.0 && any(pass.InverseScaleOrRadiance.xyz > 0.0))
    {
        const int2 size = int2(shadowDepth.get_width(), shadowDepth.get_height());
        const float2 spread = float2(pass.RotationOrLight.w, pass.InverseScaleOrRadiance.w);
        visibility = ShadowVisibility(shadowDepth, size, coordinate, gradient, spread, diffuse);
    }
    return float4(UnpackAlbedo(surface.z) * (0.25 + diffuse * visibility * pass.InverseScaleOrRadiance.xyz), 1.0);
}

#define LIBE_RAY_CONSTANT constant
#include "RayLightingSampling.inc"

bool RayIsVisible(raytracing::instance_acceleration_structure scene, float3 origin, float3 direction, float maxDistance)
{
    const raytracing::ray ray(origin, direction, 0.0, maxDistance);
    raytracing::intersector<raytracing::instancing> query;
    query.assume_geometry_type(raytracing::geometry_type::triangle);
    query.accept_any_intersection(true);
    return query.intersect(ray, scene, 0xff).type == raytracing::intersection_type::none;
}

fragment float2 RayVisibilityPixel(LightingVertexOutput input [[stage_in]], constant PassConstants& pass [[buffer(1)]],
    raytracing::instance_acceleration_structure scene [[buffer(2)]],
    texture2d<float, access::read> geometry [[texture(1)]])
{
    const uint2 pixel = uint2(input.Position.xy);
    const float4 surface = geometry.read(pixel);
    if (surface.w < 0.0)
    {
        discard_fragment();
    }

    const float3 normal = UnpackNormal(surface.xy);
    const float3 light = pass.RotationOrLight.xyz;
    const float diffuse = saturate(dot(normal, light));
    const float4 clip = float4(input.ClipXY, surface.w, 1.0);
    const float4 world = TransformPosition(clip, pass.Rows);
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
            visible += RayIsVisible(scene, origin, direction, kAmbientRayRadius) ? 1u : 0u;
        }
        ambient = AmbientVisibility(visible);
    }

    float visibility = 1.0;
    if (diffuse > 0.0 && any(pass.InverseScaleOrRadiance.xyz > 0.0))
    {
        const float2 rotation = RaySampleRotation(pixel, 0xc13fa9a9u);
        const float3 tangent = RayTangent(light) * pass.RotationOrLight.w;
        const float3 bitangent = cross(light, tangent);
        uint visible = 0;
        for (uint i = 0; i < kShadowRayCount; ++i)
        {
            const float2 sample = RotateRaySample(kShadowRayDisk[i], rotation);
            const float3 direction = normalize(light + sample.x * tangent + sample.y * bitangent);
            visible += RayIsVisible(scene, origin, direction, 1e20) ? 1u : 0u;
        }
        visibility = float(visible) / float(kShadowRayCount);
    }
    return float2(visibility, ambient);
}

using VisibilityTexture = texture2d<float, access::read>;
using GeometryTexture = texture2d<float, access::read>;
float2 ReadVisibility(VisibilityTexture texture, int2 pixel)
{
    return texture.read(uint2(pixel)).xy;
}
float4 ReadGeometry(GeometryTexture texture, int2 pixel)
{
    return texture.read(uint2(pixel));
}

#include "RayVisibilityFilter.inc"

struct RayLightingConstants
{
    PassConstants Pass;
    float4 Viewport;
};

fragment float4 RayLightingPixel(LightingVertexOutput input [[stage_in]], constant RayLightingConstants& constants [[buffer(1)]],
    VisibilityTexture rays [[texture(0)]], GeometryTexture geometry [[texture(1)]])
{
    constant PassConstants& pass = constants.Pass;
    const int2 pixel = int2(input.Position.xy);
    const float4 surface = ReadGeometry(geometry, pixel);
    if (surface.w < 0.0)
    {
        discard_fragment();
    }

    const float3 normal = UnpackNormal(surface.xy);
    const float4 world = TransformPosition(float4(input.ClipXY, surface.w, 1.0), pass.Rows);
    const float2 visibility = FilterRayVisibility(rays, geometry, pixel, constants.Viewport, surface.w, normal,
        world, pass.Rows[0], pass.Rows[1], pass.Rows[2]);
    const float diffuse = saturate(dot(normal, pass.RotationOrLight.xyz));
    return float4(UnpackAlbedo(surface.z) * (0.25 * visibility.y +
        diffuse * visibility.x * pass.InverseScaleOrRadiance.xyz), 1.0);
}
