float GetSkyStars(float3 direction)
{
    // Stereographic projection of the upper hemisphere keeps stars fixed in world space.
    const float2 uv = (1.01 + direction.xz / (1.0 + direction.y)) * 128.0;
    const float2 cell = floor(uv);
    uint hash = uint(cell.x) * 1597334677u ^ uint(cell.y) * 3812015801u;
    hash ^= hash >> 16u;
    hash *= 2246822519u;
    hash ^= hash >> 13u;
    const float2 offset = float2(float(hash & 255u), float((hash >> 8u) & 255u)) / 255.0;
    const float distanceToStar = length(uv - cell - (0.25 + 0.5 * offset));
    const float brightness = float((hash >> 16u) & 255u) / 255.0;
    return smoothstep(0.88, 1.0, brightness) * (1.0 - smoothstep(0.04, 0.18, distanceToStar));
}

float3 GetSkyRadiance(float3 ray, float3 towardSun, float3 sunRadiance)
{
    const float3 direction = normalize(ray);
    const float sunAngle = clamp(dot(direction, towardSun), 0.0, 1.0);
    const float elevation = max(direction.y, 0.0);
    const float3 horizon = float3(0.58, 0.70, 0.82);
    const float3 zenith = float3(0.045, 0.19, 0.47);
    const float3 ground = float3(0.125, 0.137, 0.155);
    const float3 dayGradient = LIBE_SKY_MIX(horizon, zenith, sqrt(elevation));
    const float terrainBlend = smoothstep(-0.20, 0.025, direction.y);
    const float3 radiance = min(sunRadiance, float3(4.0, 4.0, 4.0));
    if (max(radiance.x, max(radiance.y, radiance.z)) <= 0.0)
    {
        return LIBE_SKY_MIX(ground, dayGradient, terrainBlend) * 0.45;
    }

    const float sunHeight = towardSun.y;
    const float day = smoothstep(0.02, 0.30, sunHeight);
    const float night = 1.0 - smoothstep(-0.36, -0.10, sunHeight);
    const float3 tint = 0.45 + 0.70 * (1.0 - exp(-1.6 * radiance));
    const float sunsetGlow = pow(sunAngle, 5.0) * (1.0 - smoothstep(0.0, 0.45, elevation));
    const float3 duskHorizon = float3(0.51, 0.19, 0.115) + sunsetGlow * float3(0.55, 0.22, 0.025);
    const float3 duskGradient = LIBE_SKY_MIX(duskHorizon, float3(0.040, 0.035, 0.12), sqrt(elevation));
    float3 sky = LIBE_SKY_MIX(duskGradient, dayGradient, day) * tint;
    const float3 nightGradient = LIBE_SKY_MIX(float3(0.016, 0.024, 0.055), float3(0.002, 0.005, 0.019),
        sqrt(elevation));
    sky = LIBE_SKY_MIX(sky, nightGradient, night);
    if (night > 0.0 && direction.y > 0.0)
    {
        sky += night * smoothstep(0.0, 0.25, elevation) * GetSkyStars(direction) * float3(0.62, 0.74, 1.0);
    }

    const float3 terrain = ground * (0.45 + 0.55 * day) * (1.0 - 0.89 * night);
    const float sun = 0.20 * pow(sunAngle, 24.0) + 0.7 * smoothstep(0.9995, 0.9998, sunAngle);
    const float sunVisibility = smoothstep(-0.06, 0.02, sunHeight);
    const float3 sunColor = LIBE_SKY_MIX(float3(1.0, 0.43, 0.17), float3(1.0, 0.79, 0.51), day);
    return LIBE_SKY_MIX(terrain, sky, terrainBlend) + sun * sunVisibility * radiance * sunColor;
}
