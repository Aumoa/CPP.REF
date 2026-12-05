#define LIBE_SKY_MIX lerp
#include "SkyLighting.inc"

static const float kReflectionDistance = 40.0;
static const float kGlossyReflectionStart = 0.15;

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
