float4 TraceTransparency(uint2 pixel)
{
    const float2 clipXY = ((float2(pixel) + 0.5 - Pass.Viewport.xy) / Pass.Viewport.zw) *
        float2(2.0, -2.0) + float2(-1.0, 1.0);
    const float opaqueDepth = Geometry.Load(int3(pixel, 0)).w;
    // The two lateral rows have zero W in both projections. Their spare lanes carry
    // depth coefficients so the light and camera stay available for reflection hits.
    const float3 projection = float3(Pass.Rows[0].w, Pass.Rows[1].w, float(IsPerspectiveView()));
    const float4 nearPosition = Pass.Rows[3] + float4(clipXY.x * Pass.Rows[0].xyz + clipXY.y * Pass.Rows[1].xyz, 0.0);
    const float4 endPosition = nearPosition + (opaqueDepth >= 0.0 ? opaqueDepth : 1.0) * Pass.Rows[2];
    const float3 origin = nearPosition.xyz / nearPosition.w;
    const float3 segment = endPosition.xyz / endPosition.w - origin;
    const float distance = length(segment);
    if (distance <= 0.0)
    {
        return 0.0;
    }

    RayDesc ray = {origin, 0.0, segment / distance, distance};
    // Ray distance is radial. Project it onto the camera axis to match raster device-Z linearization.
    const float nearDepth = LinearSurfaceDepth(0.0, projection);
    const float forwardRate = projection.z != 0.0 ? dot(ray.Direction, ReflectionViewForward()) : 1.0;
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
        SurfaceInput input = ReadRaySurfaceInput(hit, header);
        input.SceneViewport = Pass.Viewport;
        input.ScreenUv = (float2(pixel) + 0.5 - Pass.Viewport.xy) / Pass.Viewport.zw;
        input.DepthProjection = projection;
        input.SceneRight = Pass.Rows[0].xyz;
        input.SceneUp = Pass.Rows[1].xyz;
        input.LightDirection = Pass.RotationOrLight.xyz;
        input.LightRadiance = Pass.InverseScaleOrRadiance.xyz;
        input.ReflectionsEnabled = uint(Pass.RotationOrLight.w > 0.0);
        input.SurfaceDepth = nearDepth + hit.Distance * forwardRate;
        input.RaySource = hit.Instance + 1u;
        input.RayPrimitive = hit.Primitive;
        const uint materialRow = asuint(RaySurfaces[header + 4u].x);
        const float4 tint = EvaluateRayTransparency(id, input, materialRow);
        const float coverage = (1.0 - accumulated.a) * saturate(tint.a);
        accumulated += float4(tint.rgb * coverage, coverage);

        // Advance past this hit without a world-space gap between layers.
        ray.TMin = asfloat(asuint(hit.Distance) + 1u);
    }
    return accumulated;
}
