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
    // Use a stable cone in world space. Rough surfaces use a wider lobe.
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
