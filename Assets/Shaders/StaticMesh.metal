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
#include "RayShadowSampling.inc"

fragment float4 RayLightingPixel(LightingVertexOutput input [[stage_in]], constant PassConstants& pass [[buffer(1)]],
    raytracing::instance_acceleration_structure scene [[buffer(2)]],
    texture2d<float, access::read> geometry [[texture(1)]])
{
    const float4 surface = geometry.read(uint2(input.Position.xy));
    if (surface.w < 0.0)
    {
        discard_fragment();
    }

    const float3 normal = UnpackNormal(surface.xy);
    const float3 light = pass.RotationOrLight.xyz;
    const float diffuse = saturate(dot(normal, light));
    float visibility = 1.0;
    if (diffuse > 0.0 && any(pass.InverseScaleOrRadiance.xyz > 0.0))
    {
        const float4 clip = float4(input.ClipXY, surface.w, 1.0);
        const float4 world = TransformPosition(clip, pass.Rows);
        const float3 position = world.xyz / world.w;
        const float3 up = abs(light.y) < 0.95 ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
        const float3 tangent = normalize(cross(up, light)) * pass.RotationOrLight.w;
        const float3 bitangent = cross(light, tangent);
        raytracing::intersector<raytracing::instancing> query;
        query.assume_geometry_type(raytracing::geometry_type::triangle);
        query.accept_any_intersection(true);
        uint visible = 0;
        for (uint i = 0; i < kShadowRayCount; ++i)
        {
            raytracing::ray ray;
            ray.origin = position + normal * 0.001;
            ray.direction = normalize(light + tangent * kShadowRayDisk[i].x + bitangent * kShadowRayDisk[i].y);
            ray.min_distance = 0.0;
            ray.max_distance = 1e20;
            visible += query.intersect(ray, scene, 0xff).type == raytracing::intersection_type::none ? 1u : 0u;
        }
        visibility = float(visible) / float(kShadowRayCount);
    }
    return float4(UnpackAlbedo(surface.z) * (0.25 + diffuse * visibility * pass.InverseScaleOrRadiance.xyz), 1.0);
}
