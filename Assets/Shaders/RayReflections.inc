float3 SampleRayReflection(float3 origin, float3 direction)
{
    const RayDesc ray = {origin, 0.0, direction, kReflectionDistance};
    const RayHit intersection = FindClosestRayHit(ray, kOpaqueRayMask);
    if (intersection.Distance < 0.0)
    {
        return ReflectionSky(direction);
    }

    const uint header = intersection.Instance * 6u;
    const float4 info = RaySurfaces[header];
    float4 values[2] = {RaySurfaces[header + 4u], RaySurfaces[header + 5u]};
    float2 reflectance = info.yz;
    uint shadingModel;
    const SurfaceInput surfaceInput = {ReadRaySurfaceNormal(intersection, header)};
    const SurfaceOutput surface = EvaluateRaySurface(uint(info.x), surfaceInput, values, reflectance, shadingModel);
    const float3 albedo = saturate(surface.BaseColor);
    const float3 normal = NormalizeSurfaceNormal(surface.WorldNormal);
    const float metallic = saturate(reflectance.y);
    const float3 hit = origin + direction * intersection.Distance;

    if (shadingModel == kSurfaceUnlit)
    {
        return albedo;
    }

    const float3 towardLight = Pass.RotationOrLight.xyz;
    const float3 radiance = Pass.InverseScaleOrRadiance.xyz;
    if (shadingModel == kSurfaceToonFace)
    {
        return ShadeToonFace(albedo, normal, towardLight, radiance);
    }
    const float diffuse = dot(normal, towardLight);
    float visibility = 1.0;
    if (HasShadow() && diffuse > 0.0 && any(radiance > 0.0))
    {
        visibility = RayIsVisible(hit + normal * kSurfaceRayBias, towardLight, 1e20) ? 1.0 : 0.0;
    }
    if (shadingModel == kSurfaceToon)
    {
        return ShadeToon(albedo, normal, towardLight, -direction, radiance, float2(visibility, 1.0));
    }
    return albedo * (1.0 - metallic) * (0.25 + saturate(diffuse) * visibility * radiance);
}

float3 TraceReflection(uint2 pixel, float4 surface, float4 clip)
{
    const ReflectionSample reflection = PrepareReflection(surface, clip);
    const ReflectionCone cone = PrepareReflectionCone(reflection, pixel);
    float3 radiance = 0.0;
    for (uint sample = 0; sample < reflection.Count; ++sample)
    {
        radiance += SampleRayReflection(reflection.Origin, ReflectionDirection(reflection, cone, sample));
    }
    radiance /= float(max(reflection.Count, 1u));
    return ComposeReflection(reflection, radiance);
}
