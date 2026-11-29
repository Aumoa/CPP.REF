#define LIBE_SKY_MIX lerp
#include "SkyLighting.inc"

static const float kReflectionDistance = 40.0;

bool IsPerspectiveView()
{
    return Pass.Rows[2].w != 0.0;
}

float3 ReflectionViewForward()
{
    return -normalize(cross(Pass.Rows[0].xyz, Pass.Rows[1].xyz));
}

struct ReflectionSample
{
    float3 Origin;
    float3 Direction;
    float3 Normal;
    float3 Weight;
    float Roughness;
    float TraceWeight;
    uint Count;
};

ReflectionSample PrepareReflection(float4 surface, float4 clip)
{
    ReflectionSample sample = (ReflectionSample)0;
    if (surface.x < 0.0)
    {
        return sample;
    }

    const float2 reflectance = UnpackReflectance(surface.xy);
    const float traceWeight = 1.0 - smoothstep(0.40, 0.70, reflectance.x);
    const float materialWeight = lerp(traceWeight, 1.0, reflectance.y);
    if (materialWeight == 0.0)
    {
        return sample;
    }

    const float4 world = TransformPosition(clip, Pass.Rows);
    const float3 position = world.xyz / world.w;
    const float3 view = IsPerspectiveView() ? normalize(Pass.CameraPosition.xyz - position) : -ReflectionViewForward();
    const float3 normal = UnpackNormal(surface.xy);
    const float facing = saturate(dot(normal, view));
    if (facing <= 0.0)
    {
        return sample;
    }

    const float3 f0 = lerp(float3(0.04, 0.04, 0.04), UnpackAlbedo(surface.z), reflectance.y);
    const float fresnel = pow(1.0 - facing, 5.0);
    sample.Origin = position + normal * 0.012;
    sample.Direction = reflect(-view, normal);
    sample.Normal = normal;
    sample.Weight = (f0 + (1.0 - f0) * fresnel) * materialWeight;
    sample.Roughness = reflectance.x;
    sample.TraceWeight = traceWeight;
    sample.Count = traceWeight == 0.0 ? 0u : (reflectance.x > 0.15 ? 3u : 1u);
    return sample;
}

float3 ReflectionDirection(ReflectionSample sample, uint index)
{
    if (index == 0)
    {
        return sample.Direction;
    }
    // Use a stable cone in world space. Both reflection methods use the same lobe.
    const float3 axis = abs(sample.Direction.y) > 0.95 ? float3(1.0, 0.0, 0.0) : float3(0.0, 1.0, 0.0);
    const float3 tangent = normalize(cross(axis, sample.Direction));
    const float3 bitangent = cross(sample.Direction, tangent);
    const float angle = dot(sample.Origin, float3(2.13, 1.73, 2.67));
    const float3 offset = cos(angle) * tangent + sin(angle) * bitangent;
    const float spread = sample.Roughness * sample.Roughness * 0.65;
    const float3 direction = normalize(sample.Direction + (index == 1 ? spread : -spread) * offset);
    return dot(direction, sample.Normal) > 0.0 ? direction : sample.Direction;
}

float3 ReflectionSky(float3 direction)
{
    return GetSkyRadiance(direction, Pass.RotationOrLight.xyz, Pass.InverseScaleOrRadiance.xyz);
}

float3 ComposeReflection(ReflectionSample sample, float3 tracedRadiance)
{
    if (!any(sample.Weight > 0.0))
    {
        return 0.0;
    }

    if (sample.TraceWeight < 1.0)
    {
        const float3 skyDirection = lerp(sample.Direction, sample.Normal, sample.Roughness * sample.Roughness);
        tracedRadiance = lerp(ReflectionSky(skyDirection), tracedRadiance, sample.TraceWeight);
    }
    return sample.Weight * tracedRadiance;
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

float ViewDepthFromDeviceDepth(float depth)
{
    if (IsPerspectiveView())
    {
        return rcp(depth * Pass.Rows[2].w + Pass.Rows[3].w);
    }
    const float3 nearPoint = Pass.Rows[3].xyz - Pass.CameraPosition.xyz;
    return dot(nearPoint + depth * Pass.Rows[2].xyz, ReflectionViewForward());
}

float2 PixelToClip(int2 pixel)
{
    return (float2(pixel) + 0.5 - Pass.Viewport.xy) / Pass.Viewport.zw * float2(2.0, -2.0) +
        float2(-1.0, 1.0);
}

bool MayIntersectDepthTile(float2 bounds, float2 depthMapping, float2 ray, bool perspective)
{
    if (bounds.y < 0.0)
    {
        return false;
    }

    const float2 surface = bounds * depthMapping.x + depthMapping.y;
    const float2 surfaceRange = float2(min(surface.x, surface.y), max(surface.x, surface.y));
    const float2 rayRange = float2(min(ray.x, ray.y), max(ray.x, ray.y));
    const float after = surfaceRange.x - rayRange.y;
    const float before = rayRange.x - surfaceRange.y;
    const float surfaceEnd = after > before ? surfaceRange.x : surfaceRange.y;
    const float rayEnd = after > before ? rayRange.y : rayRange.x;
    const float product = surfaceEnd * rayEnd;
    // Test the closest endpoints. The fine-test tolerance grows more slowly than the depth gap.
    const float tolerance = perspective ? 0.076 * product + min(0.16 * product, 0.02 * rayEnd) :
        0.076 + min(0.16, 0.02 * surfaceEnd);
    return max(after, before) <= tolerance;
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
    const int fineWidth = (int(width) + 3) / 4;
    // Cache the last overlapping tiles while walking their child cells.
    int2 coarseCandidate = int2(-1, -1);
    int2 fineCandidate = int2(-1, -1);

    // Cap work without increasing stride. Long rays fall back if they exhaust the budget.
    const uint kMaxVisitedPixels = 512;
    uint visited = 0;
    while (visited < kMaxVisitedPixels)
    {
        if (any(pixel < viewMin) || any(pixel >= viewEnd))
        {
            break;
        }

        const int2 coarseTile = pixel / 16;
        const int2 fineTile = pixel / 4;
        int tileSize = 0;
        int2 tile = int2(0, 0);
        if (any(coarseTile != coarseCandidate))
        {
            tileSize = 16;
            tile = coarseTile;
        }
        else if (any(fineTile != fineCandidate))
        {
            tileSize = 4;
            tile = fineTile;
        }
        if (tileSize != 0)
        {
            const bool coarse = tileSize == 16;
            const int2 tileBoundary = (tile + max(step, 0)) * tileSize;
            const float2 boundaryCrossing = (float2(tileBoundary) - start.Pixel) * float2(step) * cellWidth;
            const float2 crossing = float2(abs(delta.x) > 1e-8 ? boundaryCrossing.x : 2.0,
                abs(delta.y) > 1e-8 ? boundaryCrossing.y : 2.0);
            const float tileLeave = min(1.0, min(crossing.x, crossing.y));
            const float tileParameter = firstDepth + tileLeave * depthStep;
            const float2 bounds = DepthHierarchy.Load(int3(tile + int2(coarse ? fineWidth : 0, 0), 0));
            if (!MayIntersectDepthTile(bounds, float2(depthScale, depthOffset),
                float2(enterParameter, tileParameter), perspective))
            {
                if (tileLeave >= 1.0)
                {
                    break;
                }

                const float2 position = start.Pixel + delta * tileLeave;
                const int2 across = tileBoundary + min(step, 0);
                const int2 following = int2(crossing.x <= tileLeave ? across.x :
                    int(step.x < 0 ? ceil(position.x) - 1.0 : floor(position.x)),
                    crossing.y <= tileLeave ? across.y :
                    int(step.y < 0 ? ceil(position.y) - 1.0 : floor(position.y)));
                const uint skipped = uint(abs(following.x - pixel.x) + abs(following.y - pixel.y));
                visited += max(skipped, 1u);
                pixel = following;
                enter = tileLeave;
                enterParameter = tileParameter;
                const float2 boundary = float2(pixel + max(step, 0));
                nextCrossing = (boundary - start.Pixel) * float2(step) * cellWidth;
                nextCrossing = float2(abs(delta.x) > 1e-8 ? nextCrossing.x : 2.0,
                    abs(delta.y) > 1e-8 ? nextCrossing.y : 2.0);
                continue;
            }

            if (coarse)
            {
                coarseCandidate = tile;
                // Descend to the smaller tile without spending a pixel step.
                continue;
            }
            fineCandidate = tile;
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
