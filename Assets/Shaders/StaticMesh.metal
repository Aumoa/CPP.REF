#include <metal_stdlib>
using namespace metal;

struct MeshConstants
{
    float4 Rows[4];
    float4 Rotation;
    float4 InverseScale;
    float4 TowardLight;
    float4 Radiance;
};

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

vertex VertexOutput VertexMain(VertexInput input [[stage_in]], constant MeshConstants& mesh [[buffer(1)]])
{
    const float3 position = input.Position;
    const float3 scaledNormal = input.Normal * mesh.InverseScale.xyz;
    const float3 twiceCross = 2.0 * cross(mesh.Rotation.xyz, scaledNormal);
    return
    {
        position.x * mesh.Rows[0] + position.y * mesh.Rows[1] + position.z * mesh.Rows[2] + mesh.Rows[3],
        input.Color,
        scaledNormal + mesh.Rotation.w * twiceCross + cross(mesh.Rotation.xyz, twiceCross),
    };
}

fragment float4 PixelMain(VertexOutput input [[stage_in]], constant MeshConstants& mesh [[buffer(1)]])
{
    const float lengthSquared = dot(input.Normal, input.Normal);
    const float diffuse = lengthSquared > 0.0
        ? saturate(dot(input.Normal, mesh.TowardLight.xyz) * rsqrt(lengthSquared))
        : 0.0;
    return float4(input.Color * (0.25 + diffuse * mesh.Radiance.xyz), 1.0);
}
