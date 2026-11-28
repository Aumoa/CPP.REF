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

struct DepthMapConstants
{
    float4 Rows[4];
};

LIBE_BINDING(2, 0) ConstantBuffer<DepthMapConstants> DepthMap : register(b1);
LIBE_BINDING(0, 0) Texture2D<float> ShadowDepth : register(t0);

float4 TransformPosition(float4 position, float4 rows[4])
{
    return position.x * rows[0] + position.y * rows[1] + position.z * rows[2] + position.w * rows[3];
}

float4 DepthVertex(float3 position : POSITION) : SV_Position
{
    return TransformPosition(float4(position, 1.0), Mesh.Rows);
}

struct VertexOutput
{
    float4 Position : SV_Position;
    float3 Color : COLOR;
    float3 Normal : NORMAL;
    float4 ShadowPosition : TEXCOORD0;
};

VertexOutput VertexMain(float3 position : POSITION, float3 color : COLOR, float3 normal : NORMAL)
{
    const float3 scaledNormal = normal * Mesh.InverseScale.xyz;
    const float3 twiceCross = 2.0 * cross(Mesh.Rotation.xyz, scaledNormal);
    const float4 clip = TransformPosition(float4(position, 1.0), Mesh.Rows);
    VertexOutput output =
    {
        clip,
        color,
        scaledNormal + Mesh.Rotation.w * twiceCross + cross(Mesh.Rotation.xyz, twiceCross),
        TransformPosition(clip, DepthMap.Rows),
    };
    return output;
}

float ShadowVisibility(float4 position, float diffuse)
{
    const float3 light = position.xyz / position.w;
    const float2 uv = light.xy * float2(0.5, -0.5) + 0.5;
    if (any(uv < 0.0) || any(uv > 1.0) || light.z < 0.0 || light.z > 1.0)
    {
        return 1.0;
    }

    uint width;
    uint height;
    ShadowDepth.GetDimensions(width, height);
    const int2 dimensions = int2(width, height);
    const int2 center = int2(uv * dimensions);
    const float depth = light.z - (0.00025 + 0.00125 * (1.0 - diffuse));
    float visible = 0.0;
    [unroll]
    for (int y = -1; y <= 1; ++y)
    {
        [unroll]
        for (int x = -1; x <= 1; ++x)
        {
            const int2 texel = clamp(center + int2(x, y), int2(0, 0), dimensions - 1);
            visible += depth <= ShadowDepth.Load(int3(texel, 0)) ? 1.0 : 0.0;
        }
    }
    return visible / 9.0;
}

float4 PixelMain(VertexOutput input) : SV_Target
{
    const float lengthSquared = dot(input.Normal, input.Normal);
    const float diffuse = lengthSquared > 0.0
        ? saturate(dot(input.Normal, Mesh.TowardLight.xyz) * rsqrt(lengthSquared))
        : 0.0;
    const float visibility = diffuse > 0.0 && any(Mesh.Radiance.xyz > 0.0)
        ? ShadowVisibility(input.ShadowPosition, diffuse) : 1.0;
    return float4(input.Color * (0.25 + diffuse * visibility * Mesh.Radiance.xyz), 1.0);
}
