#if LIBE_SHADER_VULKAN && LIBE_SHADER_RAY_DISPATCH
LIBE_BINDING(1, 0) RaytracingAccelerationStructure RayScene : register(t2);
LIBE_BINDING(2, 0) StructuredBuffer<float4> RaySurfaces : register(t3);
#else
LIBE_BINDING(0, 2) RaytracingAccelerationStructure RayScene : register(t2);
LIBE_BINDING(1, 2) StructuredBuffer<float4> RaySurfaces : register(t3);
#endif
#define LIBE_RAY_CONSTANT static const
#include "RayLightingSampling.inc"

// Match the instance masks in RhiFrame.h.
static const uint kOpaqueRayMask = 0x01;
static const uint kTranslucentRayMask = 0x02;
static const uint kFaceShadowRayMask = 0x04;
static const uint kSurfaceOverlayRayMask = 0x08;
static const uint kRaySurfaceHeaderRows = 7u;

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

[shader("anyhit")]
void RayFaceShadowAnyHit(inout RayHit hit, BuiltInTriangleIntersectionAttributes attributes)
{
    if (uint(RaySurfaces[InstanceID() * kRaySurfaceHeaderRows].w) != hit.Instance)
    {
        IgnoreHit();
    }
}
#endif

bool FaceShadowRayIsVisible(float3 origin, float3 direction, float distance, uint faceShadowGroup)
{
    const RayDesc ray = {origin, 0.0, direction, distance};
#if LIBE_SHADER_RAY_DISPATCH
    RayHit hit = (RayHit)0;
    hit.Instance = faceShadowGroup;
    TraceRay(RayScene, RAY_FLAG_FORCE_NON_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH |
        RAY_FLAG_SKIP_CLOSEST_HIT_SHADER, kFaceShadowRayMask, 0, 0, 0, ray, hit);
    return hit.Distance < 0.0;
#else
    RayQuery<RAY_FLAG_FORCE_NON_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> query;
    query.TraceRayInline(RayScene, RAY_FLAG_NONE, kFaceShadowRayMask, ray);
    while (query.Proceed())
    {
        if (query.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE &&
            uint(RaySurfaces[query.CandidateInstanceIndex() * kRaySurfaceHeaderRows].w) == faceShadowGroup)
        {
            query.CommitNonOpaqueTriangleHit();
        }
    }
    return query.CommittedStatus() == COMMITTED_NOTHING;
#endif
}

bool RayIsVisible(float3 origin, float3 direction, float maxDistance)
{
    const RayDesc ray = {origin, 0.0, direction, maxDistance};
#if LIBE_SHADER_RAY_DISPATCH
    RayHit hit = (RayHit)0;
    TraceRay(RayScene, RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH |
        RAY_FLAG_SKIP_CLOSEST_HIT_SHADER, kOpaqueRayMask, 0, 0, 0, ray, hit);
    return hit.Distance < 0.0;
#else
    RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> query;
    query.TraceRayInline(RayScene, RAY_FLAG_NONE, kOpaqueRayMask, ray);
    while (query.Proceed())
    {
        // Opaque triangles are committed by traversal without exposing candidates to the shader.
    }
    return query.CommittedStatus() == COMMITTED_NOTHING;
#endif
}

RayHit FindClosestRayHit(RayDesc ray, uint instanceMask)
{
    RayHit hit = (RayHit)0;
#if LIBE_SHADER_RAY_DISPATCH
    TraceRay(RayScene, RAY_FLAG_FORCE_OPAQUE, instanceMask, 0, 0, 0, ray, hit);
#else
    RayQuery<RAY_FLAG_FORCE_OPAQUE> query;
    query.TraceRayInline(RayScene, RAY_FLAG_NONE, instanceMask, ray);
    while (query.Proceed())
    {
        // Traverse until the closest triangle is committed.
    }
    hit.Distance = -1.0;
    if (query.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
    {
        hit.Distance = query.CommittedRayT();
        hit.Instance = query.CommittedInstanceIndex();
        hit.Primitive = query.CommittedPrimitiveIndex();
        hit.Barycentrics = query.CommittedTriangleBarycentrics();
    }
#endif
    return hit;
}

float3 ReadRaySurfaceNormal(RayHit hit, uint header)
{
    const float4 rowX = RaySurfaces[header + 1u];
    const uint firstVertex = uint(rowX.w) + hit.Primitive * 3u;
    const float2 bary = hit.Barycentrics;
    const float3 localNormal = RaySurfaces[firstVertex].xyz * (1.0 - bary.x - bary.y) +
        RaySurfaces[firstVertex + 1u].xyz * bary.x + RaySurfaces[firstVertex + 2u].xyz * bary.y;
    return NormalizeSurfaceNormal(float3(dot(rowX.xyz, localNormal),
        dot(RaySurfaces[header + 2u].xyz, localNormal), dot(RaySurfaces[header + 3u].xyz, localNormal)));
}

