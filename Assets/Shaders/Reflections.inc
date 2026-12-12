#define LIBE_SKY_MIX lerp
#include "SkyLighting.inc"

#include "ScreenReflection.hlsli"

bool IsPerspectiveView()
{
    return Pass.Rows[2].w != 0.0;
}

float3 ReflectionViewForward()
{
    return -normalize(cross(Pass.Rows[0].xyz, Pass.Rows[1].xyz));
}

float3 OffsetDepthSurfaceRay(float4 world, float3 normal, float minimumOffset)
{
    const float3 position = world.xyz / world.w;
    // Device depth loses world-space precision with distance. Project its
    // reconstruction derivative onto the surface normal, allowing four float
    // depth steps for rasterization and inverse-transform rounding. A fixed
    // world-space offset alone can leave the origin beneath a distant receiver.
    const float3 depthDerivative = (Pass.Rows[2].xyz - position * Pass.Rows[2].w) / world.w;
    const float depthError = abs(dot(normal, depthDerivative)) * 2.384185791015625e-7;
    return position + normal * (minimumOffset + depthError);
}

ReflectionSample PrepareReflection(float4 surface, float4 clip)
{
    ReflectionSample sample = (ReflectionSample)0;
    if (surface.x < 0.0 || IsToonSurface(surface))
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
    sample.Origin = OffsetDepthSurfaceRay(world, normal, 0.012);
    sample.Direction = reflect(-view, normal);
    sample.Normal = normal;
    sample.Weight = (f0 + (1.0 - f0) * fresnel) * materialWeight;
    sample.Roughness = reflectance.x;
    sample.TraceWeight = traceWeight;
    sample.Count = traceWeight == 0.0 ? 0u : (reflectance.x > kGlossyReflectionStart ? 3u : 1u);
    return sample;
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
