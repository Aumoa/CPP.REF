#pragma once
#include "GBuffer.inc"

static const float kReflectionDistance = 40.0;
static const float kGlossyReflectionStart = 0.15;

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

struct ReflectionCone
{
    float3 Tangent;
    float3 Bitangent;
    float RadiusOffset;
};

ReflectionCone PrepareReflectionCone(ReflectionSample sample, uint2 pixel)
{
    ReflectionCone cone = (ReflectionCone)0;
    if (sample.Count <= 1)
    {
        return cone;
    }

    // Vary the cone samples between pixels so the fixed ray budget does not
    // produce coherent, offset copies of the reflected geometry.
    uint hash = pixel.x * 0x9e3779b9u ^ pixel.y * 0x85ebca6bu ^ 0x5ec041u;
    hash ^= hash >> 16u;
    hash *= 0x7feb352du;
    hash ^= hash >> 15u;
    hash *= 0x846ca68bu;
    hash ^= hash >> 16u;
    const float angle = float(hash & 0xffffu) * (6.28318530718 / 65536.0);
    float sine;
    float cosine;
    sincos(angle, sine, cosine);

    const float3 axis = abs(sample.Direction.y) > 0.95 ? float3(1.0, 0.0, 0.0) : float3(0.0, 1.0, 0.0);
    const float3 tangent = normalize(cross(axis, sample.Direction));
    const float3 bitangent = cross(sample.Direction, tangent);
    const float spread = 0.65 * (sample.Roughness * sample.Roughness - kGlossyReflectionStart * kGlossyReflectionStart);
    cone.Tangent = (cosine * tangent + sine * bitangent) * spread;
    cone.Bitangent = (cosine * bitangent - sine * tangent) * spread;
    cone.RadiusOffset = (float(hash >> 16u) + 0.5) / 65536.0;
    return cone;
}

float3 ReflectionDirection(ReflectionSample sample, ReflectionCone cone, uint index)
{
    if (sample.Count == 1)
    {
        return sample.Direction;
    }
    const float2 directions[] =
    {
        float2(1.0, 0.0), float2(-0.5, 0.8660254), float2(-0.5, -0.8660254),
    };
    const float2 directionInDisk = directions[index] * sqrt((float(index) + cone.RadiusOffset) / 3.0);
    const float3 direction = normalize(sample.Direction + cone.Tangent * directionInDisk.x + cone.Bitangent * directionInDisk.y);
    return dot(direction, sample.Normal) > 0.0 ? direction : reflect(direction, sample.Normal);
}

// Camera-relative positions. Right and Up are the first two inverse view-projection rows.
struct ScreenReflectionView
{
    float4 Viewport;
    float3 Right;
    float3 Up;
    float3 Forward;
    uint Perspective;
    // Device Z maps affinely to depth (orthographic) or reciprocal depth (perspective).
    float DepthScale;
    float DepthOffset;
};

float3 ReflectionPosition(ScreenReflectionView view, float2 uv, float depth)
{
    const float2 clip = uv * float2(2.0, -2.0) + float2(-1.0, 1.0);
    const float3 lateral = clip.x * view.Right + clip.y * view.Up;
    return view.Forward * depth + lateral * (view.Perspective != 0u ? depth : 1.0);
}

struct ProjectedReflectionPoint
{
    float2 Pixel;
    float ViewDepth;
};

ProjectedReflectionPoint ProjectReflectionPoint(ScreenReflectionView view, float3 delta)
{
    // The first two inverse clip rows are the camera basis divided by projection scale.
    const float3 right = view.Right;
    const float3 up = view.Up;
    const float viewDepth = dot(delta, view.Forward);
    const float2 ndc = float2(dot(delta, right) / dot(right, right), dot(delta, up) / dot(up, up)) /
        (view.Perspective != 0u ? max(viewDepth, 1e-5) : 1.0);
    const ProjectedReflectionPoint projected =
    {
        view.Viewport.xy + view.Viewport.zw * (ndc * float2(0.5, -0.5) + 0.5),
        viewDepth,
    };
    return projected;
}

float TraceScreenReflection(Texture2D<float4> geometry, ScreenReflectionView view, float3 origin,
    float3 direction, int2 receiver, out int2 hitPixel)
{
    hitPixel = receiver;
    const bool perspective = view.Perspective != 0u;
    const float3 forward = view.Forward;
    const float depthScale = view.DepthScale;
    const float depthOffset = view.DepthOffset;
    const ProjectedReflectionPoint start = ProjectReflectionPoint(view, origin);
    const float nearDepth = (perspective ? rcp(depthOffset) : depthOffset) + 0.001;
    if (start.ViewDepth < nearDepth)
    {
        return 0.0;
    }

    const float heading = dot(direction, forward);
    const float distance = heading < 0.0 ? min(kReflectionDistance, (nearDepth - start.ViewDepth) / heading) :
        kReflectionDistance;
    const ProjectedReflectionPoint end = ProjectReflectionPoint(view, origin + direction * distance);
    const float2 delta = end.Pixel - start.Pixel;
    const float pixelLength = max(abs(delta.x), abs(delta.y));
    if (pixelLength < 1e-5)
    {
        return 0.0;
    }

    uint width;
    uint height;
    geometry.GetDimensions(width, height);
    const int2 viewMin = int2(view.Viewport.xy);
    const int2 viewEnd = min(viewMin + int2(view.Viewport.zw), int2(width, height));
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
            const float4 surface = geometry.Load(int3(pixel, 0));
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
            if (surface.w >= 0.0 && parameterGap <= maxGap && !IsCameraOnlySurface(surface))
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
                        const float2 uv = (float2(pixel) + 0.5 - view.Viewport.xy) / view.Viewport.zw;
                        const float3 center = ReflectionPosition(view, uv, perspective ? rcp(sceneParameter) : sceneParameter);
                        const float worldFraction = dot(origin - center, normal) / (facing * distance);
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
