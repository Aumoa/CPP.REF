#ifndef LIBE_SKY_SUN_INCLUDED
#define LIBE_SKY_SUN_INCLUDED

static const float kSunDiskEdgeCosine = 0.9995;
static const float kSunDiskCoreCosine = 0.9998;

float GetSkyDaylight(float sunHeight)
{
    return smoothstep(0.02, 0.30, sunHeight);
}

float GetSkySunVisibility(float sunHeight)
{
    return smoothstep(-0.06, 0.02, sunHeight);
}

float3 GetSkySunColor(float3 sunRadiance, float daylight)
{
    return min(sunRadiance, 4.0) * lerp(float3(1.0, 0.43, 0.17), float3(1.0, 0.79, 0.51), daylight);
}
#endif
