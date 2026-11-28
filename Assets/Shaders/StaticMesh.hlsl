#include "ShaderPlatform.hlsli"

struct MeshConstants
{
    float4 Rows[4];
    float4 Rotation;
    float4 InverseScale;
    float4 TowardLight;
    float4 Radiance;
};

LIBE_PUSH_CONSTANT(MeshConstants, Mesh, 0);

struct VertexOutput
{
    float4 Position : SV_Position;
    float3 Color : COLOR;
    float3 Normal : NORMAL;
};

VertexOutput VertexMain(float3 position : POSITION, float3 color : COLOR, float3 normal : NORMAL)
{
    const float3 scaledNormal = normal * Mesh.InverseScale.xyz;
    const float3 twiceCross = 2.0 * cross(Mesh.Rotation.xyz, scaledNormal);
    VertexOutput output =
    {
        position.x * Mesh.Rows[0] + position.y * Mesh.Rows[1] + position.z * Mesh.Rows[2] + Mesh.Rows[3],
        color,
        scaledNormal + Mesh.Rotation.w * twiceCross + cross(Mesh.Rotation.xyz, twiceCross),
    };
    return output;
}

float4 PixelMain(VertexOutput input) : SV_Target
{
    const float lengthSquared = dot(input.Normal, input.Normal);
    const float diffuse = lengthSquared > 0.0
        ? saturate(dot(input.Normal, Mesh.TowardLight.xyz) * rsqrt(lengthSquared))
        : 0.0;
    return float4(input.Color * (0.25 + diffuse * Mesh.Radiance.xyz), 1.0);
}
