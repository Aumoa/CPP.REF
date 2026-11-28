float3 GetSkyRadiance(float3 ray)
{
    const float3 direction = normalize(ray);
    const float3 sunDirection = normalize(float3(0.35, 0.38, -1.0));
    const float sunAngle = max(dot(direction, sunDirection), 0.0);
    const float elevation = max(direction.y, 0.0);
    const float3 horizon = float3(0.58, 0.70, 0.82);
    const float3 zenith = float3(0.045, 0.19, 0.47);
    const float3 ground = float3(0.125, 0.137, 0.155);
    const float3 sky = LIBE_SKY_MIX(horizon, zenith, sqrt(elevation));
    const float3 backdrop = LIBE_SKY_MIX(ground, sky, smoothstep(-0.20, 0.025, direction.y));
    const float sun = 0.20 * pow(sunAngle, 24.0) + 0.7 * smoothstep(0.9995, 0.9998, sunAngle);
    return backdrop + sun * float3(1.0, 0.79, 0.51);
}
