#if LIBE_SHADER_VULKAN && LIBE_SHADER_RAY_DISPATCH
LIBE_BINDING(4, 0) Texture2D<float4> RayBaseColors : register(t0);
#else
LIBE_BINDING(0, 0) Texture2D<float4> RayBaseColors : register(t0);
#endif

float2 ReadRayVertexUv(uint firstRow, uint vertex)
{
    const float4 row = RaySurfaces[firstRow + vertex / 2u];
    return (vertex & 1u) == 0u ? row.xy : row.zw;
}

float2 ReadRaySurfaceUv(RayHit hit, uint firstRow)
{
    if (firstRow == 0u)
    {
        return 0.0;
    }
    const uint vertex = hit.Primitive * 3u;
    const float2 bary = hit.Barycentrics;
    return ReadRayVertexUv(firstRow, vertex) * (1.0 - bary.x - bary.y) +
        ReadRayVertexUv(firstRow, vertex + 1u) * bary.x + ReadRayVertexUv(firstRow, vertex + 2u) * bary.y;
}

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

float3 ShadeRayReflection(RayHit intersection, float3 origin, float3 direction)
{
    if (intersection.Distance < 0.0)
    {
        return ReflectionSky(direction);
    }

    const uint header = intersection.Instance * kRaySurfaceHeaderRows;
    const float4 info = RaySurfaces[header];
    float4 values[2] = {RaySurfaces[header + 4u], RaySurfaces[header + 5u]};
    float2 reflectance = info.yz;
    uint shadingModel;
    float2 toonLighting;
    const SurfaceInput surfaceInput = {ReadRaySurfaceNormal(intersection, header)};
    const SurfaceOutput surface = EvaluateRaySurface(uint(info.x), surfaceInput, values, reflectance, shadingModel,
        toonLighting);
    const float4 texture = RaySurfaces[header + 6u];
    const float2 uv = ReadRaySurfaceUv(intersection, uint(texture.w));
    const float3 albedo = saturate(surface.BaseColor * SampleRayBaseColor(uv, texture).rgb);
    const float3 normal = NormalizeSurfaceNormal(surface.WorldNormal);
    const float metallic = saturate(reflectance.y);
    const float3 hit = origin + direction * intersection.Distance;

    if (shadingModel == kSurfaceUnlit)
    {
        return albedo;
    }

    const float3 towardLight = Pass.RotationOrLight.xyz;
    const float3 radiance = Pass.InverseScaleOrRadiance.xyz;
#if LIBE_WITH_TOON_RENDERING
    if (shadingModel == kSurfaceToonFace)
    {
        return ShadeToonFace(albedo, normal, towardLight, radiance);
    }
#endif
    const float diffuse = dot(normal, towardLight);
    float visibility = 1.0;
    if (HasShadow() && diffuse > 0.0 && any(radiance > 0.0))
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

float4 CompositeRayOverlayLayers(RayHit hit)
{
    const uint header = hit.Instance * kRaySurfaceHeaderRows;
    const float4 geometry = RaySurfaces[header + 6u];
    const uint first = uint(geometry.x);
    const uint count = uint(-RaySurfaces[header].w);
    const float2 uv = ReadRaySurfaceUv(hit, uint(geometry.w));
    const SurfaceInput input = {ReadRaySurfaceNormal(hit, header)};

    float4 result = 0.0;
    for (uint layer = 0u; layer < count; ++layer)
    {
        const uint row = first + layer * 3u;
        const float4 texture = RaySurfaces[row];
        const float4 values[2] = {RaySurfaces[row + 1u], RaySurfaces[row + 2u]};
        const float4 color = saturate(EvaluateRayTransparency(uint(texture.w), input, values) *
            SampleRayBaseColor(uv, texture));
        result = float4(color.rgb * color.a, color.a) + (1.0 - color.a) * result;
    }
    return result;
}

float3 SampleRayReflection(float3 origin, float3 direction)
{
    RayDesc ray = {origin, 0.0, direction, kReflectionDistance};
    RayHit hit = FindClosestRayHit(ray, kOpaqueRayMask | kSurfaceOverlayRayMask);
    if (hit.Distance < 0.0 || RaySurfaces[hit.Instance * kRaySurfaceHeaderRows].w >= 0.0)
    {
        return ShadeRayReflection(hit, origin, direction);
    }

    // A separate opaque hit bounds the overlay stack, including cases where
    // an overlay and the opaque surface share a depth.
    const RayHit opaque = FindClosestRayHit(ray, kOpaqueRayMask);
    ray.TMax = opaque.Distance < 0.0 ? ray.TMax : opaque.Distance;
    float4 accumulated = 0.0;
    const uint maxOverlayHits = 16u;
    for (uint step = 0u; step < maxOverlayHits && hit.Distance >= 0.0 && hit.Distance < ray.TMax; ++step)
    {
        accumulated += (1.0 - accumulated.a) * CompositeRayOverlayLayers(hit);
        if (accumulated.a >= 1.0 || step + 1u == maxOverlayHits)
        {
            break;
        }

        ray.TMin = asfloat(asuint(hit.Distance) + 1u);
        if (ray.TMin >= ray.TMax)
        {
            break;
        }
        hit = FindClosestRayHit(ray, kSurfaceOverlayRayMask);
    }
    return accumulated.rgb + (1.0 - accumulated.a) * ShadeRayReflection(opaque, origin, direction);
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
