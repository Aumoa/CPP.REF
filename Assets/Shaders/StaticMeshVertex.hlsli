#pragma once
#include "ShaderPlatform.hlsli"
#include "GBuffer.inc"

struct PassConstants
{
    float4 Rows[4];
    float4 RotationOrLight;
    float4 InverseScaleOrRadiance;
    float4 Viewport;
    float4 CameraPosition;
#if LIBE_SHADER_RAY_SURFACE
    // Raster receiver only. The two preceding rows still contain material properties.
    float4 RayLight;
    float4 RayRadiance;
    float4 RayCameraAndShader;
#endif
};

LIBE_PUSH_CONSTANT(PassConstants, Pass, 0);

float4 TransformPosition(float4 position, float4 rows[4])
{
    return position.x * rows[0] + position.y * rows[1] + position.z * rows[2] + position.w * rows[3];
}

#if !LIBE_SHADER_RAY_DISPATCH && !LIBE_SHADER_RAY_COMPUTE
float2 UnpackNormalPair(float packed)
{
    const uint bits = uint(packed);
    const uint2 lanes = uint2(bits & 4095u, bits >> 12);
    return float2(int2(lanes ^ 2048u) - 2048) / 2047.0;
}

// Scene-sampling draws share 128 push-constant bytes between geometry, camera and material.
// The first three clip W coefficients are proportional to Z in perspective and zero in ortho.
// Their slots and the normal slots hold the inverse projection axes instead.
float3 SceneGeometryRow(float3 row, float3 right, float3 up, float3 forward)
{
    return row.x * right + row.y * up + row.z * forward;
}

VertexOutput SceneVertex(float3 position, float2 uv, float3 normal)
{
    const float3 right = float3(Pass.Rows[0].w, Pass.Rows[1].w, Pass.Rows[2].w);
    const float3 up = Pass.RotationOrLight.xyz;
    const float3 forward = -normalize(cross(right, up)) / Pass.InverseScaleOrRadiance.z;
    const float3 x = SceneGeometryRow(Pass.Rows[0].xyz, right, up, forward);
    const float3 y = SceneGeometryRow(Pass.Rows[1].xyz, right, up, forward);
    const float3 z = SceneGeometryRow(Pass.Rows[2].xyz, right, up, forward);
    const float3 cofactor = cross(y, z);
    const float3 transformed = normal.x * cofactor + normal.y * cross(z, x) + normal.z * cross(x, y);
    float4 clip = TransformPosition(float4(position, 1.0), Pass.Rows);
    const float3 depth = float3(Pass.Rows[0].z, Pass.Rows[1].z, Pass.Rows[2].z);
    clip.w = abs(Pass.RotationOrLight.w) == 4.0
        ? dot(position, depth) / Pass.InverseScaleOrRadiance.z + Pass.Rows[3].w : 1.0;
    const VertexOutput output = {clip, uv, dot(x, cofactor) < 0.0 ? -transformed : transformed};
    return output;
}

float3 TransformGeometryNormal(float3 normal)
{
    if (Pass.RotationOrLight.w == 2.0)
    {
        const float3 diagonal = Pass.RotationOrLight.xyz;
        const float2 first = UnpackNormalPair(Pass.InverseScaleOrRadiance.x);
        const float2 second = UnpackNormalPair(Pass.InverseScaleOrRadiance.y);
        const float2 third = UnpackNormalPair(Pass.InverseScaleOrRadiance.z);
        return normal.x * float3(diagonal.x, first) + normal.y * float3(second.x, diagonal.y, second.y) +
            normal.z * float3(third, diagonal.z);
    }

    const float3 scaled = normal * Pass.InverseScaleOrRadiance.xyz;
    const float3 twiceCross = 2.0 * cross(Pass.RotationOrLight.xyz, scaled);
    return scaled + Pass.RotationOrLight.w * twiceCross + cross(Pass.RotationOrLight.xyz, twiceCross);
}

VertexOutput VertexMain(float3 position : POSITION, float3 uv : COLOR, float3 normal : NORMAL)
{
#if defined(LIBE_SURFACE_VERTEX_OFFSET)
    const float4 properties[2] = {Pass.Viewport, Pass.CameraPosition};
    position += LIBE_SURFACE_VERTEX_OFFSET(uv.xy, ReadMaterialParameters(properties));
#endif
    if (abs(Pass.RotationOrLight.w) >= 3.0)
    {
        return SceneVertex(position, uv.xy, normal);
    }
    VertexOutput output =
    {
        TransformPosition(float4(position, 1.0), Pass.Rows),
        uv.xy,
        TransformGeometryNormal(normal),
    };
    return output;
}
#endif
