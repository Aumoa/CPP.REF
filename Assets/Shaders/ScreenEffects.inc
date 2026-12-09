// Raster effect implementations consume the same G-buffer and output slots as ray effects.
#if !LIBE_SHADER_RAY_DISPATCH && !LIBE_SHADER_RAY_COMPUTE
LIBE_BINDING(0, 0) Texture2D<float> ShadowDepth : register(t6);

float4 ShadowMapVertex(float3 position : POSITION) : SV_Position
{
    return TransformPosition(float4(position, 1.0), Pass.Rows);
}

float2 ShadowMapPixel(LightingVertexOutput input) : SV_Target0
{
    const int2 pixel = int2(input.Position.xy);
    const float4 surface = Geometry.Load(int3(pixel, 0));
    if (surface.w < 0.0 || IsUnlitSurface(surface))
    {
        discard;
    }
    // This pass receives camera clip -> light clip, not clip -> world.
    const float4 shadow = TransformPosition(float4(input.ClipXY, surface.w, 1.0), Pass.Rows);
    const float3 ndc = shadow.xyz / shadow.w;
    const float2 uv = ndc.xy * float2(0.5, -0.5) + 0.5;
    if (any(uv < 0.0) || any(uv > 1.0) || ndc.z < 0.0 || ndc.z > 1.0)
    {
        return 1.0;
    }
    uint width;
    uint height;
    ShadowDepth.GetDimensions(width, height);
    const int2 size = int2(width, height);
    const int2 center = int2(uv * float2(size));
    const float slope = 1.0 - saturate(dot(UnpackNormal(surface.xy), Pass.RotationOrLight.xyz));
    const float depth = ndc.z - (0.0003 + slope * 0.001);
    float visible = 0.0;
    for (int y = -1; y <= 1; ++y)
    {
        for (int x = -1; x <= 1; ++x)
        {
            visible += depth <= ShadowDepth.Load(int3(clamp(center + int2(x, y), 0, size - 1), 0)) ? 1.0 : 0.0;
        }
    }
    return (visible / 9.0).xx;
}

float2 PixelToClip(float2 pixel)
{
    return (pixel + 0.5 - Pass.Viewport.xy) / Pass.Viewport.zw * float2(2.0, -2.0) + float2(-1.0, 1.0);
}

float3 SurfacePosition(int2 pixel, float depth)
{
    const float4 world = TransformPosition(float4(PixelToClip(pixel), depth, 1.0), Pass.Rows);
    return world.xyz / world.w;
}

float2 ProjectWorld(float3 position)
{
    const float3 delta = position - Pass.CameraPosition.xyz;
    const float3 right = Pass.Rows[0].xyz;
    const float3 up = Pass.Rows[1].xyz;
    const float viewDepth = dot(delta, ReflectionViewForward());
    const float2 ndc = float2(dot(delta, right) / dot(right, right), dot(delta, up) / dot(up, up)) /
        (IsPerspectiveView() ? max(viewDepth, 1e-5) : 1.0);
    return Pass.Viewport.xy + Pass.Viewport.zw * (ndc * float2(0.5, -0.5) + 0.5);
}

bool InView(int2 pixel)
{
    return all(pixel >= int2(Pass.Viewport.xy)) && all(pixel < int2(Pass.Viewport.xy + Pass.Viewport.zw));
}

float2 SsaoPixel(LightingVertexOutput input) : SV_Target0
{
    const int2 pixel = int2(input.Position.xy);
    const float4 surface = Geometry.Load(int3(pixel, 0));
    if (surface.w < 0.0 || IsUnlitSurface(surface))
    {
        discard;
    }
    const float3 position = SurfacePosition(pixel, surface.w);
    const float3 normal = UnpackNormal(surface.xy);
    const float radius = 0.75;
    const float pixelRadius = clamp(length(ProjectWorld(position + normalize(Pass.Rows[0].xyz) * radius) -
        (float2(pixel) + 0.5)), 2.0, 96.0);
    // Rotated spiral sampling; geometric range and horizon tests reject unrelated depth layers.
    const float rotation = frac(dot(float2(pixel), float2(0.06711056, 0.00583715))) * 6.2831853;
    float occlusion = 0.0;
    for (uint index = 0; index < 16; ++index)
    {
        const float angle = rotation + float(index) * 2.39996323;
        const float distance = sqrt((float(index) + 0.5) / 16.0) * pixelRadius;
        const int2 tap = pixel + int2(round(float2(cos(angle), sin(angle)) * distance));
        if (!InView(tap))
        {
            continue;
        }
        const float4 neighbor = Geometry.Load(int3(tap, 0));
        if (neighbor.w < 0.0)
        {
            continue;
        }
        const float3 delta = SurfacePosition(tap, neighbor.w) - position;
        const float lengthSquared = dot(delta, delta);
        const float horizon = max(0.0, dot(normal, delta) - 0.015);
        occlusion += saturate(horizon * rsqrt(max(lengthSquared, 1e-6)) * 2.0) *
            saturate(1.0 - lengthSquared / (radius * radius));
    }
    return saturate(1.0 - occlusion / 16.0).xx;
}

struct ProjectedReflectionPoint
{
    float2 Pixel;
    float ViewDepth;
};

ProjectedReflectionPoint ProjectReflectionPoint(float3 world)
{
    // The first two inverse clip rows are the camera basis divided by projection scale.
    const float3 delta = world - Pass.CameraPosition.xyz;
    const float3 right = Pass.Rows[0].xyz;
    const float3 up = Pass.Rows[1].xyz;
    const float viewDepth = dot(delta, ReflectionViewForward());
    const float2 ndc = float2(dot(delta, right) / dot(right, right), dot(delta, up) / dot(up, up)) /
        (IsPerspectiveView() ? max(viewDepth, 1e-5) : 1.0);
    const ProjectedReflectionPoint projected =
    {
        Pass.Viewport.xy + Pass.Viewport.zw * (ndc * float2(0.5, -0.5) + 0.5),
        viewDepth,
    };
    return projected;
}

float TraceScreenReflection(float3 origin, float3 direction, int2 receiver, out int2 hitPixel)
{
    hitPixel = receiver;
    const bool perspective = IsPerspectiveView();
    const float3 forward = ReflectionViewForward();
    // Device depth maps affinely to reciprocal view depth in perspective and to view depth in orthographic views.
    const float depthScale = perspective ? Pass.Rows[2].w : dot(Pass.Rows[2].xyz, forward);
    const float depthOffset = perspective ? Pass.Rows[3].w :
        dot(Pass.Rows[3].xyz - Pass.CameraPosition.xyz, forward);
    const ProjectedReflectionPoint start = ProjectReflectionPoint(origin);
    const float nearDepth = (perspective ? rcp(depthOffset) : depthOffset) + 0.001;
    if (start.ViewDepth < nearDepth)
    {
        return 0.0;
    }

    const float heading = dot(direction, forward);
    const float distance = heading < 0.0 ? min(kReflectionDistance, (nearDepth - start.ViewDepth) / heading) :
        kReflectionDistance;
    const ProjectedReflectionPoint end = ProjectReflectionPoint(origin + direction * distance);
    const float2 delta = end.Pixel - start.Pixel;
    const float pixelLength = max(abs(delta.x), abs(delta.y));
    if (pixelLength < 1e-5)
    {
        return 0.0;
    }

    uint width;
    uint height;
    Geometry.GetDimensions(width, height);
    const int2 viewMin = int2(Pass.Viewport.xy);
    const int2 viewEnd = min(viewMin + int2(Pass.Viewport.zw), int2(width, height));
    int2 pixel = int2(floor(start.Pixel));
    const int2 step = int2(delta.x >= 0.0 ? 1 : -1, delta.y >= 0.0 ? 1 : -1);
    const float2 cellWidth = rcp(max(abs(delta), 1e-8));
    const float boundaryTolerance = 0.10 / pixelLength;
    const float2 firstBoundary = float2(pixel + max(step, 0));
    float2 nextCrossing = abs(firstBoundary - start.Pixel) * cellWidth;
    // A component parallel to the grid lines never crosses a boundary on that axis.
    nextCrossing = float2(abs(delta.x) > 1e-8 ? nextCrossing.x : 2.0,
        abs(delta.y) > 1e-8 ? nextCrossing.y : 2.0);

    const float firstDepth = perspective ? rcp(start.ViewDepth) : start.ViewDepth;
    const float lastDepth = perspective ? rcp(end.ViewDepth) : end.ViewDepth;
    const float depthStep = lastDepth - firstDepth;
    float enter = 0.0;
    float enterParameter = firstDepth;
    float confidence = 0.0;
    // Cap work without increasing stride. Long rays fall back if they exhaust the budget.
    const uint kMaxVisitedPixels = 512;
    uint visited = 0;
    while (visited < kMaxVisitedPixels)
    {
        if (any(pixel < viewMin) || any(pixel >= viewEnd))
        {
            break;
        }

        const float leave = min(1.0, min(nextCrossing.x, nextCrossing.y));
        const float leaveParameter = firstDepth + leave * depthStep;
        if (leave > enter && any(pixel != receiver))
        {
            const float4 surface = Geometry.Load(int3(pixel, 0));
            const float sceneParameter = surface.w * depthScale + depthOffset;
            const float nearestParameter = clamp(sceneParameter, min(enterParameter, leaveParameter),
                max(enterParameter, leaveParameter));
            const float parameterGap = abs(sceneParameter - nearestParameter);
            // Convert the view-depth tolerance into the ray's linear parameter space.
            // For perspective, multiplying by both reciprocal depths removes the divisions.
            const float depthProduct = sceneParameter * nearestParameter;
            const float maxGap = perspective ?
                0.075 * depthProduct + min(0.16 * depthProduct, 0.02 * nearestParameter) :
                0.075 + min(0.16, sceneParameter * 0.02);
            if (surface.w >= 0.0 && parameterGap <= maxGap)
            {
                float hitFraction = -1.0;
                float hitConfidence = 1.0;
                if (IsUnlitSurface(surface))
                {
                    // Unlit pixels carry depth without a surface normal.
                    const float sceneDepth = perspective ? rcp(sceneParameter) : sceneParameter;
                    const bool behindSurface = perspective ? nearestParameter < sceneParameter : nearestParameter > sceneParameter;
                    const float separation = perspective ? parameterGap / depthProduct : parameterGap;
                    const float tolerance = behindSurface ? 0.012 + min(0.030, sceneDepth * 0.002) : 0.003;
                    if (separation < tolerance)
                    {
                        hitFraction = abs(depthStep) > 1e-8 ?
                            clamp((sceneParameter - firstDepth) / depthStep, enter, leave) : (enter + leave) * 0.5;
                        hitConfidence = 1.0 - saturate(separation / tolerance);
                    }
                }
                else
                {
                    const float3 normal = UnpackNormal(surface.xy);
                    const float facing = dot(normal, -direction);
                    if (facing > 0.01)
                    {
                        // The depth sample is at the texel center. Intersect its tangent plane to account
                        // for the depth change between the point where the ray enters and leaves the texel.
                        const float4 center = TransformPosition(float4(PixelToClip(pixel), surface.w, 1.0), Pass.Rows);
                        const float worldFraction = dot(origin - center.xyz / center.w, normal) / (facing * distance);
                        if (worldFraction >= 0.0 && worldFraction <= 1.0)
                        {
                            hitFraction = perspective ?
                                worldFraction * end.ViewDepth / lerp(start.ViewDepth, end.ViewDepth, worldFraction) :
                                worldFraction;
                        }
                    }
                }

                if (hitFraction >= 0.0 && hitFraction >= enter - boundaryTolerance && hitFraction <= leave + boundaryTolerance)
                {
                    const float2 hitPosition = start.Pixel + delta * hitFraction;
                    const float2 edge = min(hitPosition - float2(viewMin), float2(viewEnd) - hitPosition);
                    confidence = saturate(min(edge.x, edge.y) / 12.0) * hitConfidence;
                    hitPixel = pixel;
                    break;
                }
            }
        }

        if (leave >= 1.0)
        {
            break;
        }

        // At a grid corner, advance both axes and skip the zero-length neighboring cells.
        const bool2 crosses = nextCrossing <= leave;
        pixel += int2(crosses.x ? step.x : 0, crosses.y ? step.y : 0);
        nextCrossing += float2(crosses.x ? cellWidth.x : 0.0, crosses.y ? cellWidth.y : 0.0);
        enter = leave;
        enterParameter = leaveParameter;
        // Measure the budget in pixel boundaries so jumping and fine traversal agree at corners.
        visited += uint(crosses.x) + uint(crosses.y);
    }
    return confidence;
}

float3 ScreenReflectedRadiance(float3 origin, float3 direction, int2 receiver)
{
    int2 pixel;
    const float confidence = TraceScreenReflection(origin, direction, receiver, pixel);
    const float3 sky = ReflectionSky(direction);
    if (confidence <= 0.0)
    {
        return sky;
    }
    const float4 surface = Geometry.Load(int3(pixel, 0));
    const float3 albedo = UnpackAlbedo(surface.z);
    const float3 normal = UnpackNormal(surface.xy);
#if LIBE_WITH_TOON_RENDERING
    if (IsToonFaceSurface(surface))
    {
        const float3 toon = ShadeToonFace(albedo, normal, Pass.RotationOrLight.xyz, Pass.InverseScaleOrRadiance.xyz);
        return lerp(sky, toon, confidence);
    }
    if (IsToonSurface(surface))
    {
        const float3 toon = ShadeToon(albedo, normal, Pass.RotationOrLight.xyz, -direction,
            Pass.InverseScaleOrRadiance.xyz, 1.0, ToonLightingParameters(surface));
        return lerp(sky, toon, confidence);
    }
#endif
    const float diffuse = saturate(dot(normal, Pass.RotationOrLight.xyz));
    const float3 radiance = IsUnlitSurface(surface) ? albedo : albedo *
        (1.0 - UnpackReflectance(surface.xy).y) * (0.25 + diffuse * Pass.InverseScaleOrRadiance.xyz);
    return lerp(sky, radiance, confidence);
}

float4 SsrPixel(LightingVertexOutput input) : SV_Target0
{
    const int2 pixel = int2(input.Position.xy);
    const float4 surface = Geometry.Load(int3(pixel, 0));
    if (surface.w < 0.0 || IsUnlitSurface(surface))
    {
        discard;
    }
    const ReflectionSample sample = PrepareReflection(surface, float4(input.ClipXY, surface.w, 1.0));
    if (!any(sample.Weight > 0.0))
    {
        return 0.0;
    }
    float3 radiance = ReflectionSky(sample.Direction);
    if (sample.Count != 0)
    {
        const ReflectionCone cone = PrepareReflectionCone(sample, uint2(pixel));
        radiance = 0.0;
        for (uint index = 0; index < sample.Count; ++index)
        {
            radiance += ScreenReflectedRadiance(sample.Origin, ReflectionDirection(sample, cone, index), pixel);
        }
        radiance /= float(sample.Count);
    }
    return float4(ComposeReflection(sample, radiance), 0.0);
}
#endif
