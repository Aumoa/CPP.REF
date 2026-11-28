float3 GetSkyRadiance(float3 ray, float3 towardSun, float3 sunRadiance)
{
    const float3 direction = normalize(ray);
    const float sunAngle = clamp(dot(direction, towardSun), 0.0, 1.0);
    const float elevation = max(direction.y, 0.0);
    const float3 horizon = float3(0.58, 0.70, 0.82);
    const float3 zenith = float3(0.045, 0.19, 0.47);
    const float3 ground = float3(0.125, 0.137, 0.155);
    const float3 sky = LIBE_SKY_MIX(horizon, zenith, sqrt(elevation));
    const float3 backdrop = LIBE_SKY_MIX(ground, sky, smoothstep(-0.20, 0.025, direction.y));
    const float sun = 0.20 * pow(sunAngle, 24.0) + 0.7 * smoothstep(0.9995, 0.9998, sunAngle);
    const float daylight = smoothstep(-0.12, 0.12, towardSun.y);
    const float3 visibleSun = daylight * min(sunRadiance, float3(4.0, 4.0, 4.0));
    const float3 skyLight = 0.45 + 0.70 * (1.0 - exp(-1.6 * visibleSun));
    return backdrop * skyLight + sun * visibleSun * float3(1.0, 0.79, 0.51);
}
