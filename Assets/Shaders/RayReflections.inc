#if LIBE_SHADER_VULKAN && LIBE_SHADER_RAY_DISPATCH
LIBE_BINDING(4, 0) Texture2D<float4> RayBaseColors : register(t0);
#else
LIBE_BINDING(0, 0) Texture2D<float4> RayBaseColors : register(t0);
#endif

float4 ReadRayColorTexel(uint texel, uint atlasWidth)
{
    return RayBaseColors.Load(int3(texel % atlasWidth, texel / atlasWidth, 0));
}

float4 SampleRayBaseColor(float2 uv, float4 texture)
{
    const uint firstTexel = asuint(texture.x);
    if (firstTexel == 0u)
    {
        return 1.0;
    }

    const float2 imageUv = float2(uv.x, 1.0 - uv.y);
    const float2 texel = clamp(imageUv * texture.yz - 0.5, 0.0, texture.yz - 1.0);
    const uint2 low = uint2(texel);
    const uint2 high = min(low + 1u, uint2(texture.yz) - 1u);
    const float2 blend = frac(texel);
    uint width, height;
    RayBaseColors.GetDimensions(width, height);
    const uint startLow = firstTexel - 1u + low.y * uint(texture.y);
    const uint startHigh = firstTexel - 1u + high.y * uint(texture.y);

    // Loads decode the sRGB texels before interpolation, matching the G-buffer sampler.
    const float4 top = lerp(ReadRayColorTexel(startLow + low.x, width),
        ReadRayColorTexel(startLow + high.x, width), blend.x);
    const float4 bottom = lerp(ReadRayColorTexel(startHigh + low.x, width),
        ReadRayColorTexel(startHigh + high.x, width), blend.x);
    return lerp(top, bottom, blend.y);
}

float3 ShadeRayReflection(RayHit intersection, float3 origin, float3 direction,
    float3 towardLight, float3 radiance, bool shadows)
{
    if (intersection.Distance < 0.0)
    {
        return ReflectionSky(direction);
    }

    const uint header = intersection.Instance * kRaySurfaceHeaderRows;
    const float4 info = RaySurfaces[header];
    const uint materialRow = asuint(RaySurfaces[header + 4u].x);
    float2 reflectance = info.yz;
    uint shadingModel;
    float2 toonLighting;
    const SurfaceInput surfaceInput = ReadRaySurfaceInput(intersection, header);
    const SurfaceOutput surface = EvaluateRaySurface(uint(info.x), surfaceInput, materialRow, reflectance, shadingModel,
        toonLighting);
    const float4 texture = RaySurfaces[header + 5u];
    const float3 albedo = saturate(surface.BaseColor * SampleRayBaseColor(surfaceInput.Uv, texture).rgb);
    const float3 normal = NormalizeSurfaceNormal(surface.WorldNormal);
    const float metallic = saturate(reflectance.y);
    const float3 hit = origin + direction * intersection.Distance;

    if (shadingModel == kSurfaceUnlit)
    {
        return albedo;
    }

#if LIBE_WITH_TOON_RENDERING
    if (shadingModel == kSurfaceToonFace)
    {
        return ShadeToonFace(albedo, normal, towardLight, radiance);
    }
#endif
    const float diffuse = dot(normal, towardLight);
    float visibility = 1.0;
    if (shadows && diffuse > 0.0 && any(radiance > 0.0))
    {
        visibility = RayIsVisible(hit + normal * kSurfaceRayBias, towardLight, 1e20) ? 1.0 : 0.0;
    }
#if LIBE_WITH_TOON_RENDERING
    if (shadingModel == kSurfaceToon)
    {
        return ShadeToon(albedo, normal, towardLight, -direction, radiance, float2(visibility, 1.0), toonLighting);
    }
#endif
    return albedo * (1.0 - metallic) * (0.25 + saturate(diffuse) * visibility * radiance);
}

float3 ShadeRayReflection(RayHit intersection, float3 origin, float3 direction)
{
    return ShadeRayReflection(intersection, origin, direction, Pass.RotationOrLight.xyz,
        Pass.InverseScaleOrRadiance.xyz, HasShadow());
}

float3 ShadeRayTransmission(RayHit hit, float3 origin, float3 direction)
{
    float3 radiance = ShadeRayReflection(hit, origin, direction);
    if (hit.Distance < 0.0)
    {
        return radiance;
    }

    const float2 decals = RaySurfaces[hit.Instance * kRaySurfaceHeaderRows + 4u].zw;
    const float4 world = float4(origin + direction * hit.Distance, 1.0);
    for (uint layer = 0u; layer < uint(decals.y); ++layer)
    {
        const uint row = uint(decals.x) + 5u * layer;
        const float3 projector = float3(dot(world, RaySurfaces[row]), dot(world, RaySurfaces[row + 1u]),
            dot(world, RaySurfaces[row + 2u]));
        if (all(abs(projector) <= 1.0))
        {
            // The atlas sampler flips Y to image coordinates, as the raster projector does.
            const float4 tint = RaySurfaces[row + 3u];
            const float4 color = SampleRayBaseColor(projector.xy * 0.5 + 0.5, RaySurfaces[row + 4u]);
            radiance = lerp(radiance, color.rgb * tint.rgb, color.a * saturate(tint.a));
        }
    }
    return radiance;
}

float4 CompositeRayOverlayLayers(RayHit hit)
{
    const uint header = hit.Instance * kRaySurfaceHeaderRows;
    const float4 geometry = RaySurfaces[header + 5u];
    const uint first = uint(geometry.x);
    const uint count = uint(-RaySurfaces[header].w);
    const SurfaceInput input = ReadRaySurfaceInput(hit, header);

    float4 result = 0.0;
    for (uint layer = 0u; layer < count; ++layer)
    {
        const uint row = first + layer * 2u;
        const float4 texture = RaySurfaces[row];
        const uint materialRow = asuint(RaySurfaces[row + 1u].x);
        const float4 color = saturate(EvaluateRayOverlay(uint(texture.w), input, materialRow) *
            SampleRayBaseColor(input.Uv, texture));
        result = float4(color.rgb * color.a, color.a) + (1.0 - color.a) * result;
    }
    return result;
}

struct LayeredRayHit
{
    RayHit Opaque;
    float4 Layers;
};

LayeredRayHit TraceRayLayers(RayDesc ray, uint layerMask, uint source, uint primitive)
{
    LayeredRayHit result = (LayeredRayHit)0;
    RayHit hit = FindClosestRayHit(ray, kOpaqueRayMask | layerMask);
    const uint instanceRow = hit.Instance * kRaySurfaceHeaderRows + 4u;
    if (hit.Distance < 0.0 || (uint(RaySurfaces[instanceRow].y) & kOpaqueRayMask) != 0u)
    {
        result.Opaque = hit;
        return result;
    }

    // Let opaque geometry win depth ties and provide the destination behind the layers.
    result.Opaque = FindClosestRayHit(ray, kOpaqueRayMask);
    ray.TMax = result.Opaque.Distance < 0.0 ? ray.TMax : result.Opaque.Distance;
    const uint maxOverlayHits = 16u;
    const uint maxTranslucentHits = 8u;
    uint overlays = 0u;
    uint translucent = 0u;
    for (uint step = 0u; step < maxOverlayHits + maxTranslucentHits + 1u &&
        hit.Distance >= 0.0 && hit.Distance < ray.TMax; ++step)
    {
        const uint header = hit.Instance * kRaySurfaceHeaderRows;
        if (RaySurfaces[header].w < 0.0)
        {
            result.Layers += (1.0 - result.Layers.a) * CompositeRayOverlayLayers(hit);
            if (++overlays == maxOverlayHits)
            {
                layerMask &= ~kSurfaceOverlayRayMask;
            }
        }
        else if (hit.Instance + 1u != source || hit.Primitive != primitive)
        {
            // Evaluate only the local color, with no recursive ray or screen-space sampling.
            const SurfaceInput surface = ReadRaySurfaceInput(hit, header);
            const SecondarySurfaceInput input = {ray.Origin + ray.Direction * hit.Distance,
                surface.WorldNormal, ray.Direction, surface.Uv};
            const uint materialRow = asuint(RaySurfaces[header + 4u].x);
            const float4 color = EvaluateSecondaryRaySurface(uint(RaySurfaces[header].x), input, materialRow);
            const float coverage = (1.0 - result.Layers.a) * saturate(color.a);
            result.Layers += float4(color.rgb * coverage, coverage);
            if (++translucent == maxTranslucentHits)
            {
                layerMask &= ~kSecondaryTranslucentRayMask;
            }
        }
        if (result.Layers.a >= 1.0 || layerMask == 0u)
        {
            break;
        }

        ray.TMin = asfloat(asuint(hit.Distance) + 1u);
        if (ray.TMin >= ray.TMax)
        {
            break;
        }
        hit = FindClosestRayHit(ray, layerMask);
    }
    return result;
}

float3 SampleRayReflection(float3 origin, float3 direction)
{
    const RayDesc ray = {origin, 0.0, direction, kReflectionDistance};
    const LayeredRayHit hit = TraceRayLayers(ray, kSurfaceOverlayRayMask | kSecondaryTranslucentRayMask, 0u, 0u);
    return hit.Layers.rgb + (1.0 - hit.Layers.a) * ShadeRayReflection(hit.Opaque, origin, direction);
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
