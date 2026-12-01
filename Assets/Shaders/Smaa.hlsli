#include "ShaderPlatform.hlsli"

struct SmaaConstants
{
    float4 Metrics;
    float4 Viewport;
};
LIBE_PUSH_CONSTANT(SmaaConstants, Pass, 0);
LIBE_BINDING(0, 0) Texture2D<float4> Input0 : register(t0);
LIBE_BINDING(2, 0) Texture2D<float4> Input1 : register(t1);
LIBE_BINDING(3, 0) Texture2D<float4> Input2 : register(t2);
LIBE_BINDING(1, 0) SamplerState LinearSampler : register(s0);

float2 ClampView(float2 uv)
{
    return clamp(uv, (Pass.Viewport.xy + 0.5) * Pass.Metrics.xy,
        (Pass.Viewport.xy + Pass.Viewport.zw - 0.5) * Pass.Metrics.xy);
}

// Color and neighborhood stages stay inside the current Scene/Game viewport.
// Edge searches terminate at the zero border produced by the edge stage.
#ifndef LIBE_SMAA_EDGES
#define LIBE_SMAA_EDGES 0
#endif
#ifndef LIBE_SMAA_BLEND
#define LIBE_SMAA_BLEND 0
#endif
#if LIBE_SMAA_EDGES || LIBE_SMAA_BLEND
#define SMAA_COORD(uv) ClampView(uv)
#else
#define SMAA_COORD(uv) (uv)
#endif
#define SMAA_CUSTOM_SL 1
#define SMAA_PRESET_HIGH 1
#define SMAA_RT_METRICS Pass.Metrics
#define SMAATexture2D(tex) Texture2D<float4> tex
#define SMAATexturePass2D(tex) tex
#define SMAASampleLevelZero(tex, coord) tex.SampleLevel(LinearSampler, SMAA_COORD(coord), 0)
#define SMAASample(tex, coord) SMAASampleLevelZero(tex, coord)
#define SMAASampleLevelZeroOffset(tex, coord, offset) SMAASampleLevelZero(tex, (coord) + (offset) * Pass.Metrics.xy)
#define SMAASampleOffset(tex, coord, offset) SMAASampleLevelZeroOffset(tex, coord, offset)
float4 SamplePoint(Texture2D<float4> texture, float2 uv)
{
    uint width;
    uint height;
    texture.GetDimensions(width, height);
    const int2 pixel = clamp(int2(SMAA_COORD(uv) * float2(width, height)), int2(0, 0), int2(width, height) - 1);
    float4 value = texture.Load(int3(pixel, 0));
#if LIBE_SMAA_EDGES
    // The reference color threshold is defined in non-linear color space;
    // neighborhood blending still operates on the linear-light scene sample.
    value.rgb = select(value.rgb <= 0.0031308, value.rgb * 12.92, 1.055 * pow(max(value.rgb, 0.0), 1.0 / 2.4) - 0.055);
#endif
    return value;
}
#define SMAASampleLevelZeroPoint(tex, coord) SamplePoint(tex, coord)
#define SMAASamplePoint(tex, coord) SMAASampleLevelZeroPoint(tex, coord)
#define SMAA_FLATTEN [flatten]
#define SMAA_BRANCH [branch]
#include <../../ThirdParty/Smaa/SMAA.hlsl>

struct SmaaVertexOutput
{
    float4 Position : SV_Position;
};

SmaaVertexOutput VertexMain(uint vertexId : SV_VertexID)
{
    const float2 position = float2(vertexId == 1 ? 3.0 : -1.0, vertexId == 2 ? 3.0 : -1.0);
    SmaaVertexOutput output =
    {
        float4(position, 0.0, 1.0),
    };
    return output;
}

float4 CopyPixel(SmaaVertexOutput input) : SV_Target0
{
    return Input0.Load(int3(int2(input.Position.xy), 0));
}
