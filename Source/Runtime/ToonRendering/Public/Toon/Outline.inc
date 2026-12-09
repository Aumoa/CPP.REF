bool IsToonSilhouette(Texture2D<float4> geometry, int2 pixel, float depth, int2 first, int2 last)
{
    const int2 offsets[] = {int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1)};
    for (uint index = 0; index < 4; ++index)
    {
        const int2 tap = clamp(pixel + offsets[index], first, last);
        const float4 neighbor = geometry.Load(int3(tap, 0));
        if (neighbor.w < 0.0 || (!IsToonSurface(neighbor) && neighbor.w > depth + 4e-6))
        {
            return true;
        }
    }
    return false;
}

bool IsToonOutlineEdge(Texture2D<float4> geometry, int2 pixel, int2 offset, int2 first, int2 last,
    float4 surface, float4 depthTransform, float depthOffset)
{
    const float4 neighbor = geometry.Load(int3(clamp(pixel + offset, first, last), 0));
    if (neighbor.w < 0.0)
    {
        return true;
    }
    const bool isFace = IsToonFaceSurface(surface);
    const bool neighborIsFace = IsToonFaceSurface(neighbor);
    if (neighbor.w <= surface.w || (isFace && neighborIsFace))
    {
        return false;
    }

    // Device depth is affine on a triangle. Subtract the inward slope so a
    // smooth, steep surface doesn't turn into a line across the model.
    const float inwardDepth = geometry.Load(int3(clamp(pixel - offset, first, last), 0)).w;
    const float slope = inwardDepth >= 0.0 ? max(surface.w - inwardDepth, 0.0) : 0.0;
    const float depthStep = neighbor.w - surface.w - slope;
    // Keep shallow eye intersections clean while letting the bangs outline over
    // the forehead and the face outline in front of the neck and clothes.
    float threshold = 0.012;
    if (neighborIsFace)
    {
        threshold = IsToonFaceOccluder(surface) ? 0.003 : 0.025;
    }
    else if (isFace)
    {
        threshold = IsToonSurface(neighbor) ? 0.018 : 0.04;
    }
    if (depthTransform.w != 0.0)
    {
        const float zSlope = depthTransform.w;
        const float nearInverseDepth = surface.w * zSlope + depthOffset;
        const float farInverseDepth = neighbor.w * zSlope + depthOffset;
        // Convert the depth step to view units and also keep a relative floor at a distance.
        return depthStep * abs(zSlope) >
            threshold * max(nearInverseDepth, 1.0) * farInverseDepth;
    }
    return depthStep * length(depthTransform.xyz) > threshold;
}

float ToonOutlineCoverage(Texture2D<float4> geometry, int2 pixel, float4 surface, float width,
    int2 first, int2 last, float4 depthTransform, float depthOffset)
{
    float coverage = 0.0;
    // Walk outwards and stop once the remaining taps cannot increase coverage.
    for (int step = 1; step <= int(ceil(width)); ++step)
    {
        const float axial = saturate(width + 1.0 - float(step));
        if (axial <= coverage)
        {
            break;
        }
        const int2 offsets[] =
        {
            int2(-step, 0), int2(step, 0), int2(0, -step), int2(0, step),
        };
        for (uint index = 0; index < 4; ++index)
        {
            if (IsToonOutlineEdge(geometry, pixel, offsets[index], first, last, surface, depthTransform, depthOffset))
            {
                return axial;
            }
        }
        const float diagonal = saturate(width + 1.0 - float(step) * 1.41421356);
        if (diagonal > coverage)
        {
            for (uint index = 0; index < 4; ++index)
            {
                const int2 offset = int2((index & 1) ? step : -step, (index & 2) ? step : -step);
                if (IsToonOutlineEdge(geometry, pixel, offset, first, last, surface,
                    depthTransform, depthOffset))
                {
                    coverage = diagonal;
                    break;
                }
            }
        }
    }
    return coverage;
}

float3 ToonOutlineColor(uint packed)
{
    const float3 srgb = float3((packed >> 16) & 255u, (packed >> 8) & 255u, packed & 255u) / 255.0;
    return lerp(srgb / 12.92, pow((srgb + 0.055) / 1.055, 2.4), step(0.04045, srgb));
}

float3 ApplyToonOutline(Texture2D<float4> geometry, int2 pixel, float4 surface, float3 base,
    float4 viewport, float4 depthTransform, float depthOffset, uint flags, uint color)
{
    const int2 first = int2(viewport.xy);
    const int2 last = first + int2(viewport.zw) - 1;
    if ((flags & (1u << 15u)) != 0)
    {
        return IsToonSilhouette(geometry, pixel, surface.w, first, last) ? base * 0.38 : base;
    }
    const float width = float((flags >> 16u) & 15u) * 0.5;
    if (width > 0.0)
    {
        // The group reaches full scale at 180 px, reaches its thinnest
        // stroke at 54 px, and fades out over the last 36 px.
        const float size = ToonOutlineProjectedSize(surface);
        const float opacity = smoothstep(0.1, 0.3, size);
        if (opacity > 0.0)
        {
            const float scaledWidth = lerp(0.5, width, smoothstep(0.3, 1.0, size));
            const float coverage = ToonOutlineCoverage(geometry, pixel, surface, scaledWidth,
                first, last, depthTransform, depthOffset) * opacity;
            if (coverage > 0.0)
            {
                return lerp(base, ToonOutlineColor(color), coverage);
            }
        }
    }
    return base;
}
