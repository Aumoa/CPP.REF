#include "ShaderPlatform.hlsli"
#include "ExposureEncoding.hlsli"

struct ExposureConstants
{
    float4 Viewport;
    float4 RangeAndDarkAdaptation;
    float BrightAdaptation;
};

LIBE_PUSH_CONSTANT(ExposureConstants, Pass, 0);
LIBE_BINDING(0, 0) Texture2D<float4> Input : register(t0);
LIBE_BINDING(2, 0) Texture2D<float> History : register(t1);

static const int kMeterSize = 8;

float MeterPixel(float4 position : SV_Position) : SV_Target0
{
    const int2 cell = int2(position.xy) % kMeterSize;
    const float2 first = Pass.Viewport.xy;
    const float2 extent = Pass.Viewport.zw;
    float logLuminance = 0.0;
    [unroll]
    for (int y = 0; y < 2; ++y)
    {
        [unroll]
        for (int x = 0; x < 2; ++x)
        {
            const float2 uv = (float2(cell * 2 + int2(x, y)) + 0.5) / (kMeterSize * 2);
            const int2 pixel = int2(first + min(uv * extent, extent - 1.0));
            const float3 rgb = max(Input.Load(int3(pixel, 0)).rgb, 0.0);
            const float luminance = dot(rgb, float3(0.2126, 0.7152, 0.0722));
            logLuminance += log2(max(luminance, 1.0 / 1024.0));
        }
    }
    return logLuminance * 0.25;
}

float AdaptPixel(float4 position : SV_Position) : SV_Target0
{
    const int slot = int(position.x);
    const int start = slot * kMeterSize;
    float average = 0.0;
    [loop]
    for (int y = 0; y < kMeterSize; ++y)
    {
        [unroll]
        for (int x = 0; x < kMeterSize; ++x)
        {
            average += Input.Load(int3(start + x, y, 0)).r;
        }
    }
    average /= kMeterSize * kMeterSize;

    const float target = clamp(log2(0.18) - average, Pass.RangeAndDarkAdaptation.y, Pass.RangeAndDarkAdaptation.z);
    const float encoded = History.Load(int3(slot, 0, 0));
    // Cleared slots start at the manual exposure. Live slots store strictly positive values.
    const float previous = encoded > 0.0 ? encoded - kExposureEncodingOffset : Pass.RangeAndDarkAdaptation.x;
    const float blend = target < previous ? Pass.BrightAdaptation : Pass.RangeAndDarkAdaptation.w;
    return lerp(previous, target, blend) + kExposureEncodingOffset;
}

float StorePixel(float4 position : SV_Position) : SV_Target0
{
    return Input.Load(int3(int2(position.xy), 0)).r;
}
