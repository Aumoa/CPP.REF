float4 TraceTransparency(uint2 pixel)
{
    const float2 clipXY = ((float2(pixel) + 0.5 - Pass.Viewport.xy) / Pass.Viewport.zw) *
        float2(2.0, -2.0) + float2(-1.0, 1.0);
    const float opaqueDepth = Geometry.Load(int3(pixel, 0)).w;
    const float4 nearPosition = TransformPosition(float4(clipXY, 0.0, 1.0), Pass.Rows);
    const float4 endPosition = TransformPosition(float4(clipXY, opaqueDepth >= 0.0 ? opaqueDepth : 1.0, 1.0), Pass.Rows);
    const float3 origin = nearPosition.xyz / nearPosition.w;
    const float3 segment = endPosition.xyz / endPosition.w - origin;
    const float distance = length(segment);
    if (distance <= 0.0)
    {
        return 0.0;
    }

    RayDesc ray = {origin, 0.0, segment / distance, distance};
    float4 accumulated = 0.0;
    const uint maxLayers = 16u;
    for (uint layer = 0u; layer < maxLayers && ray.TMin < ray.TMax && accumulated.a < 1.0; ++layer)
    {
        const RayHit hit = FindClosestRayHit(ray, kTranslucentRayMask);
        if (hit.Distance < 0.0 || hit.Distance >= distance)
        {
            break;
        }

        const uint header = hit.Instance * kRaySurfaceHeaderRows;
        const uint id = uint(RaySurfaces[header].x);
        const SurfaceInput input = {ReadRaySurfaceNormal(hit, header)};
        const float4 values[2] = {RaySurfaces[header + 4u], RaySurfaces[header + 5u]};
        const float4 tint = saturate(EvaluateRayTransparency(id, input, values));
        const float coverage = (1.0 - accumulated.a) * tint.a;
        accumulated += float4(tint.rgb * coverage, coverage);

        // Advance past this hit without a world-space gap between layers.
        ray.TMin = asfloat(asuint(hit.Distance) + 1u);
    }
    return accumulated;
}
