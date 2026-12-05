struct VisibilityPlane
{
    float3 DistanceStep;
    float4 HomogeneousW;
};

VisibilityPlane MakeVisibilityPlane(float4 world, float3 normal, float4 viewport,
    float4 rowX, float4 rowY, float4 rowZ)
{
    const float3 position = world.xyz / world.w;
    const float4 stepX = rowX * (2.0 / viewport.z);
    const float4 stepY = rowY * (-2.0 / viewport.w);
    const VisibilityPlane plane =
    {
        float3(dot(normal, stepX.xyz - position * stepX.w),
            dot(normal, stepY.xyz - position * stepY.w),
            dot(normal, rowZ.xyz - position * rowZ.w)),
        float4(stepX.w, stepY.w, rowZ.w, world.w),
    };
    return plane;
}

float VisibilityPlaneGap(VisibilityPlane plane, float3 offset)
{
    // In homogeneous coordinates the tangent-plane distance is linear in the
    // pixel and depth offset before the perspective divide.
    const float neighborW = plane.HomogeneousW.w + dot(plane.HomogeneousW.xyz, offset);
    return abs(dot(plane.DistanceStep, offset) / neighborW);
}

float3 FilterRayVisibility(VisibilityTexture rays, VisibilityTexture ambient, GeometryTexture geometry, int2 pixel, float4 viewport,
    float depth, float3 normal, VisibilityPlane plane, bool refineShadow, uint faceShadowGroup)
{
    // Start with the center sample and never read outside the current view.
    float3 visibility = ReadVisibility(rays, ambient, pixel, refineShadow, faceShadowGroup) * 9.0;
    float weightSum = 9.0;
    const int2 lo = int2(viewport.xy);
    const int2 hi = lo + int2(viewport.zw) - 1;

    for (int y = -2; y <= 2; ++y)
    {
        for (int x = -2; x <= 2; ++x)
        {
            const int2 tap = pixel + int2(x, y);
            if ((x == 0 && y == 0) || any(tap < lo) || any(tap > hi))
            {
                continue;
            }

            const float4 surface = ReadGeometry(geometry, tap);
            if (surface.w < 0.0 || IsUnlitSurface(surface) ||
                (faceShadowGroup != 0 && FaceShadowGroup(surface) != faceShadowGroup))
            {
                continue;
            }

            const float normalWeight = saturate((dot(normal, UnpackNormal(surface.xy)) - 0.95) * 20.0);
            if (normalWeight <= 0.0)
            {
                continue;
            }

            const float planeGap = VisibilityPlaneGap(plane, float3(x, y, surface.w - depth));
            const float depthWeight = saturate(1.0 - planeGap * 25.0);
            const float weight = float((3 - abs(x)) * (3 - abs(y))) * normalWeight * depthWeight;
            visibility += ReadVisibility(rays, ambient, tap, refineShadow, faceShadowGroup) * weight;
            weightSum += weight;
        }
    }

    return visibility / weightSum;
}
