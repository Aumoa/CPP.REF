#ifndef LIBE_SKY_MIX
#define LIBE_SKY_MIX lerp
#endif
#include "../../Shaders/SkyLighting.inc"

static const float kWaterTwoPi = 6.28318530718;
static const float kWaterFoamHeightChecked = 1.0;
static const float kWaterFoamRayTraced = 2.0;
static const float kWaterFoamOff = 3.0;
static const float2 kWaterContactDirections[] =
{
    float2(1.0, 0.0), float2(0.707107, 0.707107), float2(0.0, 1.0), float2(-0.707107, 0.707107),
    float2(-1.0, 0.0), float2(-0.707107, -0.707107), float2(0.0, -1.0), float2(0.707107, -0.707107),
};

// Height and its derivatives with respect to surface X and Z.
float3 WaterWave(float2 position, float2 waveVector, float phase, float amplitude)
{
    float sine;
    float cosine;
    sincos(dot(position, waveVector) - phase, sine, cosine);
    return amplitude * float3(sine, cosine * waveVector);
}

float3 WaterSwell(float2 position, float timeSeconds, float4 wave)
{
    if (wave.x == 0.0 || wave.y <= 0.0)
    {
        return 0.0;
    }

    float sine;
    float cosine;
    sincos(radians(wave.z), sine, cosine);
    const float waveNumber = kWaterTwoPi / max(wave.y, 0.001);
    const float phase = wave.w == 0.0 ? 0.0 :
        (fmod(timeSeconds, max(wave.y, 0.001) / abs(wave.w)) * wave.w) * waveNumber;
    return WaterWave(position, waveNumber * float2(cosine, sine), phase, max(wave.x, 0.0));
}

float3 WaterDisplacement(float2 position, float timeSeconds, float4 first, float4 second, float4 third,
    float scale, float2 suppressionMin, float2 suppressionMax, float fadeWidth)
{
    if (scale <= 0.0)
    {
        return 0.0;
    }

    float3 swell = scale * (WaterSwell(position, timeSeconds, first) +
        WaterSwell(position, timeSeconds, second) + WaterSwell(position, timeSeconds, third));
    if (fadeWidth > 0.0 && all(suppressionMax > suppressionMin))
    {
        const float2 distances = max(suppressionMin - position, position - suppressionMax);
        const float distance = max(distances.x, distances.y);
        const float blend = saturate(distance / fadeWidth);
        const float2 direction = distances.x > distances.y
            ? float2(position.x < suppressionMin.x ? -1.0 : 1.0, 0.0)
            : float2(0.0, position.y < suppressionMin.y ? -1.0 : 1.0);
        const float weight = blend * blend * (3.0 - 2.0 * blend);
        // Include the changing envelope so normals follow the height at the edge.
        const float2 gradient = direction * (6.0 * blend * (1.0 - blend) / fadeWidth);
        swell = weight * swell + float3(0.0, swell.x * gradient);
    }
    return swell;
}

float3 EvaluateWaterOffset(float2 uv, VertexOffsetParameters material)
{
    const float2 position = (uv - material.WaterUvOrigin) * material.WaterUvScale;
    const float3 swell = WaterDisplacement(position, material.PhaseOffsetSeconds,
        material.Swell1, material.Swell2, material.Swell3, material.SwellDisplacementScale,
        material.SuppressionMin, material.SuppressionMax, material.SuppressionFadeWidth);
    return float3(0.0, swell.x, 0.0);
}

float3 WaterRipples(float2 position, float timeSeconds)
{
    return WaterWave(position, float2(2.2, 6.7), 2.4 * timeSeconds, 0.015) +
        WaterWave(position, float2(-4.8, 9.2), 3.1 * timeSeconds, 0.009) +
        WaterWave(position, float2(8.9, 5.4), 2.8 * timeSeconds, 0.006) +
        WaterWave(position, float2(12.3, 22.8), 4.1 * timeSeconds, 0.0025) +
        WaterWave(position, float2(-17.1, 26.5), 4.8 * timeSeconds, 0.0018);
}

float WaterCaustics(float2 position, float timeSeconds, float depth, float maxDepth)
{
    const float shallow = smoothstep(0.0, 0.08 * maxDepth, depth) *
        (1.0 - smoothstep(0.25 * maxDepth, maxDepth, depth));
    const float3 phase = float3(dot(position, float2(13.1, 5.2)), dot(position, float2(-4.7, 17.3)),
        dot(position, float2(11.6, -12.8))) + timeSeconds * float3(1.1, -1.4, 0.7);
    const float3 ripple = sin(phase);
    const float3 crests = smoothstep(0.64, 1.0, sin(phase + 1.3 * ripple.yzx));
    return shallow * smoothstep(0.22, 1.35, dot(crests, 0.5 + 0.5 * ripple.zxy));
}

bool WaterContactProbe(SurfaceInput input, ScreenReflectionView view, float3 probe,
    float2 slope, float heightCheckDistance)
{
    const ProjectedReflectionPoint projected = ProjectReflectionPoint(view, probe);
    const float2 uv = (projected.Pixel - input.SceneViewport.xy) / input.SceneViewport.zw;
    const SceneSample sample = SampleOpaqueScene(input, uv);
    const bool blocked = projected.ViewDepth > 0.0 && sample.Valid && sample.Depth < projected.ViewDepth;
    if (!blocked || heightCheckDistance <= 0.0)
    {
        return blocked;
    }

    // Use the center of the depth texel and compare with the local tangent to the displaced water.
    const float2 depthUv = (floor(uv * input.SceneViewport.zw) + 0.5) / input.SceneViewport.zw;
    const float3 delta = ReflectionPosition(view, depthUv, sample.Depth) - probe;
    return abs(delta.y - dot(delta.xz, slope)) <= heightCheckDistance &&
        dot(delta.xz, delta.xz) <= 4.0 * heightCheckDistance * heightCheckDistance;
}

float WaterScreenContactFoam(SurfaceInput input, ScreenReflectionView view, float3 surface,
    float2 slope, float width, bool checkHeight)
{
    const float heightCheckDistance = checkHeight ? 0.35 * width : 0.0;
    float nearest = 1.0;
    // Project a world-sized footprint onto the opaque depth image. Comparing
    // depth at the projected water plane finds shore slopes and occluding sides.
    [unroll]
    for (uint index = 0u; index < 8u; ++index)
    {
        const float2 direction = kWaterContactDirections[index];
        const float3 reach = width * normalize(float3(direction.x, dot(slope, direction), direction.y));
        float clearDistance = 0.0;
        [loop]
        for (uint step = 1u; step <= 3u; ++step)
        {
            float testDistance = min(float(step) / 3.0, nearest);
            if (WaterContactProbe(input, view, surface + reach * testDistance, slope, heightCheckDistance))
            {
                [unroll]
                for (uint refinement = 0u; refinement < 2u; ++refinement)
                {
                    const float middle = 0.5 * (clearDistance + testDistance);
                    if (WaterContactProbe(input, view, surface + reach * middle, slope, heightCheckDistance))
                    {
                        testDistance = middle;
                    }
                    else
                    {
                        clearDistance = middle;
                    }
                }
                nearest = testDistance;
                break;
            }
            if (testDistance == nearest)
            {
                break;
            }
            clearDistance = testDistance;
        }
    }
    return 1.0 - smoothstep(0.1, 1.0, nearest);
}

float WaterContactFoam(SurfaceInput input, ScreenReflectionView view, float3 surface,
    float2 slope, float width, float mode)
{
#if LIBE_SHADER_RAY_QUERY || LIBE_SHADER_RAY_DISPATCH
    if (mode == kWaterFoamRayTraced && (LIBE_SHADER_RAY_SURFACE || input.RaySource != 0u))
    {
#if LIBE_SHADER_RAY_SURFACE
        const float3 origin = Pass.RayCameraAndShader.xyz + surface;
#else
        const float3 origin = Pass.CameraPosition.xyz + surface;
#endif
        float nearest = width;
        [loop]
        for (uint index = 0u; index < 8u && nearest > 0.1 * width; ++index)
        {
            const float2 horizontal = kWaterContactDirections[index];
            const float3 direction = normalize(float3(horizontal.x, dot(slope, horizontal), horizontal.y));
            const RayDesc ray = {origin, 0.0, direction, nearest};
            const RayHit hit = FindClosestRayHit(ray, kOpaqueRayMask);
            if (hit.Distance >= 0.0)
            {
                nearest = hit.Distance;
            }
        }
        return 1.0 - smoothstep(0.1, 1.0, nearest / width);
    }
#endif
    const bool checkHeight = mode == kWaterFoamHeightChecked || mode == kWaterFoamRayTraced;
    return WaterScreenContactFoam(input, view, surface, slope, width, checkHeight);
}

float3 WaterSurfaceSwell(float2 position, MaterialParameters material)
{
    return WaterDisplacement(position, material.PhaseOffsetSeconds,
        material.Swell1, material.Swell2, material.Swell3, material.SwellDisplacementScale,
        material.SuppressionMin, material.SuppressionMax, material.SuppressionFadeWidth);
}

float4 EvaluateWaterHit(SecondarySurfaceInput hit, MaterialParameters material)
{
    const float2 position = (hit.Uv - material.WaterUvOrigin) * material.WaterUvScale;
    const float3 swell = WaterSurfaceSwell(position, material);
    const float3 normal = normalize(float3(-swell.y, 1.0, -swell.z));

    // A secondary layer has no bottom depth. Approximate a slab one transition
    // depth thick and reduce its RGB transmission to a single coverage value.
    const float path = max(material.ColorTransitionDepth, 0.001) / max(abs(dot(normal, hit.RayDirection)), 0.001);
    const float3 transmission = exp(-path * max(material.AbsorptionRgb, 0.0));
    const float coverage = 1.0 - dot(transmission, float3(0.2126, 0.7152, 0.0722));
    return float4(lerp(material.ShallowTint.rgb, material.DeepTint.rgb, coverage), coverage);
}

float4 EvaluateWater(SurfaceInput input, MaterialParameters material)
{
    const bool perspective = input.DepthProjection.z != 0.0;
    const ScreenReflectionView view =
    {
        input.SceneViewport, input.SceneRight, input.SceneUp,
        -normalize(cross(input.SceneRight, input.SceneUp)), uint(perspective), 0.0, 0.0,
    };
    const float3 surface = ReflectionPosition(view, input.ScreenUv, input.SurfaceDepth);
    const float3 incident = perspective ? normalize(surface) : view.Forward;
    const SceneSample base = SampleOpaqueScene(input, input.ScreenUv);
    float path = base.Valid ? max(0.0, base.Depth - input.SurfaceDepth) /
        max(dot(incident, view.Forward), 0.001) : 50.0;
    float depth = path * abs(incident.y);
    float deep = base.Valid ? smoothstep(0.0, max(material.ColorTransitionDepth, 0.001), depth) : 1.0;

    const float2 position = (input.Uv - material.WaterUvOrigin) * material.WaterUvScale;
    const float timeSeconds = material.PhaseOffsetSeconds;
    const float rippleTime = fmod(timeSeconds, kWaterTwoPi * 10.0);
    const float3 swell = WaterSurfaceSwell(position, material);
    const float3 ripples = max(material.RippleStrength, 0.0) * WaterRipples(position + 0.4 * swell.yz, rippleTime);
    const float2 slope = swell.yz + ripples.yz * lerp(0.38, 0.83, deep);
    const float3 normal = normalize(float3(-slope.x, 1.0, -slope.y));

    float3 bottom = base.Color;
    bool hasBottom = base.Valid;
    if (material.RefractionStrength > 0.0)
    {
        // Scale the air-to-water index contrast. At unit strength the IOR is 1.333.
        const float ratio = rcp(1.0 + 0.333 * material.RefractionStrength);
        const SceneTransmission traced = SampleSceneTransmission(input, normal, ratio);
        if (traced.Valid)
        {
            hasBottom = traced.Distance >= 0.0;
            bottom = traced.Radiance;
            path = hasBottom ? traced.Distance : 50.0;
            depth = path * abs(refract(incident, normal, ratio).y);
            deep = hasBottom ? smoothstep(0.0, max(material.ColorTransitionDepth, 0.001), depth) : 1.0;
        }
        else if (base.Valid)
        {
            const float3 bend = float3(slope.x, 0.0, slope.y) * material.RefractionStrength * min(path, 0.55);
            const ProjectedReflectionPoint refracted = ProjectReflectionPoint(view, surface + bend);
            const float2 uv = (refracted.Pixel - input.SceneViewport.xy) / input.SceneViewport.zw;
            const SceneSample bent = SampleOpaqueScene(input, uv);
            if (bent.Valid && bent.Depth > refracted.ViewDepth)
            {
                bottom = bent.Color;
            }
        }
    }

    if (hasBottom && material.CausticsStrength > 0.0 && material.CausticsDepth > 0.0)
    {
        const float focus = WaterCaustics(position, rippleTime, max(0.0, depth - swell.x), material.CausticsDepth);
        const float3 light = min(max(input.LightRadiance, 0.0), 4.0) * saturate(input.LightDirection.y);
        bottom *= 1.0 + material.CausticsStrength * focus * light;
    }
    const float3 scatter = lerp(material.ShallowTint.rgb, material.DeepTint.rgb, deep);
    const float3 transmission = exp(-path * max(material.AbsorptionRgb, 0.0));
    const float3 submerged = lerp(scatter, bottom, transmission);

    const float2 mirrorSlope = swell.yz + ripples.yz * 0.28;
    const float3 mirror = normalize(float3(-mirrorSlope.x, 1.0, -mirrorSlope.y));
    const float3 bounce = reflect(incident, mirror);
    const float fresnel = 0.025 + 0.975 * pow(1.0 - saturate(dot(normal, -incident)), 5.0);
    const float3 sky = GetSkyRadiance(bounce, input.LightDirection, input.LightRadiance);
    const SceneReflection hit = SampleSceneReflection(input, mirror, material.Reflectance.x);
    const float3 reflected = lerp(sky, hit.Radiance, hit.Confidence);
    float3 color = lerp(submerged, reflected, fresnel + 0.18 * (1.0 - fresnel) * hit.Confidence);

    // Use the scene sun for a fine glint while the lower-frequency slope keeps
    // reflected silhouettes readable.
    const float sun = saturate(dot(reflect(incident, normal), input.LightDirection));
    const float glint = 0.36 * pow(sun, lerp(500.0, 20.0, saturate(material.Reflectance.x)));
    color += glint * input.LightRadiance * GetSkySunVisibility(input.LightDirection.y) * (1.0 - hit.Confidence);

    if (material.FoamMode != kWaterFoamOff && material.FoamStrength > 0.0 && material.FoamWidth > 0.0)
    {
        const float coverage = WaterContactFoam(input, view, surface, swell.yz, material.FoamWidth, material.FoamMode);
        color = lerp(color, material.FoamColor.rgb,
            coverage * saturate(material.FoamStrength) * saturate(material.FoamColor.a));
    }
    return float4(color, 1.0);
}
