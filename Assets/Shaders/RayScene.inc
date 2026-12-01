#if LIBE_SHADER_VULKAN && LIBE_SHADER_RAY_DISPATCH
LIBE_BINDING(1, 0) RaytracingAccelerationStructure RayScene : register(t2);
LIBE_BINDING(2, 0) StructuredBuffer<float4> RaySurfaces : register(t3);
#else
LIBE_BINDING(0, 2) RaytracingAccelerationStructure RayScene : register(t2);
LIBE_BINDING(1, 2) StructuredBuffer<float4> RaySurfaces : register(t3);
#endif
#define LIBE_RAY_CONSTANT static const
#include "RayLightingSampling.inc"

struct RayHit
{
    float Distance;
    uint Instance;
    uint Primitive;
    float2 Barycentrics;
};

#if LIBE_SHADER_RAY_DISPATCH
[shader("miss")]
void RayMiss(inout RayHit hit)
{
    hit.Distance = -1.0;
}

[shader("closesthit")]
void RayClosestHit(inout RayHit hit, BuiltInTriangleIntersectionAttributes attributes)
{
    hit.Distance = RayTCurrent();
    hit.Instance = InstanceID();
    hit.Primitive = PrimitiveIndex();
    hit.Barycentrics = attributes.barycentrics;
}
#endif

bool RayIsVisible(float3 origin, float3 direction, float maxDistance)
{
    const RayDesc ray = {origin, 0.0, direction, maxDistance};
#if LIBE_SHADER_RAY_DISPATCH
    RayHit hit = (RayHit)0;
    TraceRay(RayScene, RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH |
        RAY_FLAG_SKIP_CLOSEST_HIT_SHADER, 0xff, 0, 0, 0, ray, hit);
    return hit.Distance < 0.0;
#else
    RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> query;
    query.TraceRayInline(RayScene, RAY_FLAG_NONE, 0xff, ray);
    while (query.Proceed())
    {
        // Opaque triangles are committed by traversal without exposing candidates to the shader.
    }
    return query.CommittedStatus() == COMMITTED_NOTHING;
#endif
}

