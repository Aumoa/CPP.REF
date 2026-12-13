#include "ShaderPlatform.hlsli"

struct DrawConstants
{
    float2 Rotation;
    float2 Scale;
    float2 Center;
};

LIBE_PUSH_CONSTANT(DrawConstants, Draw, 0);

struct VertexOutput
{
    float4 Position : SV_Position;
    float3 Color : COLOR0;
    float2 Face : TEXCOORD0;
};

float3 Rotate(float3 v)
{
    v.xz = Draw.Rotation.x * v.xz + Draw.Rotation.y * float2(v.z, -v.x);
    // Tilt the spin axis toward the viewer by 30 degrees.
    v.yz = 0.8660254 * v.yz + 0.5 * float2(v.z, -v.y);
    return v;
}

VertexOutput VertexMain(float3 position : POSITION, float3 color : COLOR, float3 normal : NORMAL)
{
    const float3 p = Rotate(position);
    const float depth = 5.0 + p.z;
    const float2 projected = 2.25 * p.xy * Draw.Scale + depth * Draw.Center;
    const float3 light = normalize(float3(-0.45, 0.75, -0.6));
    const float diffuse = saturate(dot(Rotate(normal), light));

    // Orient the triangle in local face coordinates, including on the two caps.
    const float3 up = normal.y == 0.0 ? float3(0, 1, 0) : float3(0, 0, normal.y);
    VertexOutput output;
    output.Position = float4(projected, depth - 1.0, depth);
    output.Color = color * (0.35 + 0.9 * diffuse);
    output.Face = float2(dot(position, cross(normal, up)), dot(position, up));
    return output;
}

float4 PixelMain(VertexOutput input) : SV_Target0
{
    const float2 p = input.Face;
    const float edge = max(abs(p.x), abs(p.y));
    const float3 panel = input.Color * (1.0 + 0.25 * p.y);
    const float3 frame = lerp(panel, 0.85, smoothstep(0.975, 1.0, edge));

    // Barycentric weights reproduce the original RGB triangle on each face.
    const float top = (p.y + 0.38) / 1.14;
    const float right = (1.0 - top) * 0.5 + p.x / 1.31636;
    const float left = 1.0 - top - right;
    const float3 rgb = top * float3(1.0, 0.045, 0.16)
        + left * float3(0.035, 1.0, 0.52)
        + right * float3(0.13, 0.055, 1.0);
    const float distance = min(top, min(left, right));
    const float width = max(fwidth(distance), 0.0001);
    const float mask = smoothstep(-0.5 * width, 0.5 * width, distance);
    return float4(lerp(frame, rgb, mask), 1.0);
}
