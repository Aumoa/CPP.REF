// Match the face-caster instance mask in RhiFrame.h.
static const uint kFaceShadowRayMask = 0x04;

#if LIBE_SHADER_RAY_DISPATCH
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

float TraceToonFaceShadow(float3 origin, float3 normal, float3 light, float facingLight, float2 rotation,
    uint faceShadowGroup)
{
    // When the key grazes the face, use the face's smooth normals to aim a soft fill from above.
    const float3 fillLight = normalize(normal + float3(0.0, 0.85, 0.0));
    const float3 faceLight = normalize(lerp(fillLight, light, smoothstep(0.15, 0.55, facingLight)));
    const float kFaceShadowConeScale = 0.09;
    const float kFaceShadowDistance = 0.20;
    const uint kFaceShadowRayCount = 8;
    const float3 faceTangent = RayTangent(faceLight) * kFaceShadowConeScale;
    const float3 faceBitangent = cross(faceLight, faceTangent);
    uint faceVisible = 0;
    for (uint i = 0; i < kFaceShadowRayCount; ++i)
    {
        const float2 sample = RotateRaySample(kShadowRayDisk[i * (kShadowRayCount / kFaceShadowRayCount)], rotation);
        const float3 direction = normalize(faceLight + sample.x * faceTangent + sample.y * faceBitangent);
        faceVisible += FaceShadowRayIsVisible(origin, direction, kFaceShadowDistance, faceShadowGroup) ? 1u : 0u;
    }
    return float(faceVisible) / float(kFaceShadowRayCount);
}
