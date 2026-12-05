RayHit FindReflectionHit(RayDesc ray)
{
    RayHit hit = (RayHit)0;
#if LIBE_SHADER_RAY_DISPATCH
    TraceRay(RayScene, RAY_FLAG_FORCE_OPAQUE, 0xff, 0, 0, 0, ray, hit);
#else
    RayQuery<RAY_FLAG_FORCE_OPAQUE> query;
    query.TraceRayInline(RayScene, RAY_FLAG_NONE, 0xff, ray);
    while (query.Proceed())
    {
        // Keep traversing to the closest committed triangle.
    }
    hit.Distance = -1.0;
    if (query.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
    {
        hit.Distance = query.CommittedRayT();
        hit.Instance = query.CommittedInstanceIndex();
        hit.Primitive = query.CommittedPrimitiveIndex();
        hit.Barycentrics = query.CommittedTriangleBarycentrics();
    }
#endif
    return hit;
}

float3 SampleRayReflection(float3 origin, float3 direction)
{
    const RayDesc ray = {origin, 0.0, direction, kReflectionDistance};
    const RayHit intersection = FindReflectionHit(ray);
    if (intersection.Distance < 0.0)
    {
        return ReflectionSky(direction);
    }

    const uint header = intersection.Instance * 6u;
    const float4 rowX = RaySurfaces[header + 1u];
    const uint firstVertex = uint(rowX.w) + intersection.Primitive * 3u;
    const float2 bary = intersection.Barycentrics;
    const float3 localNormal = RaySurfaces[firstVertex].xyz * (1.0 - bary.x - bary.y) +
        RaySurfaces[firstVertex + 1u].xyz * bary.x + RaySurfaces[firstVertex + 2u].xyz * bary.y;
    float3 normal = float3(dot(rowX.xyz, localNormal),
        dot(RaySurfaces[header + 2u].xyz, localNormal), dot(RaySurfaces[header + 3u].xyz, localNormal));
    normal *= rsqrt(max(dot(normal, normal), 1e-20));
    const float4 info = RaySurfaces[header];
    float4 values[2] = {RaySurfaces[header + 4u], RaySurfaces[header + 5u]};
    float2 reflectance = info.yz;
    uint shadingModel;
    const SurfaceInput surfaceInput = {normal};
    const SurfaceOutput surface = EvaluateRaySurface(uint(info.x), surfaceInput, values, reflectance, shadingModel);
    const float3 albedo = saturate(surface.BaseColor);
    normal = NormalizeSurfaceNormal(surface.WorldNormal);
    const float metallic = saturate(reflectance.y);
    const float3 hit = origin + direction * intersection.Distance;

    if (shadingModel == kSurfaceUnlit)
    {
        return albedo;
    }

    const float3 towardLight = Pass.RotationOrLight.xyz;
    const float3 radiance = Pass.InverseScaleOrRadiance.xyz;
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
