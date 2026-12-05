float TraceAmbientOcclusion(uint2 pixel, float4 surface, float4 clip)
{
    const float3 normal = UnpackNormal(surface.xy);
    const float4 world = TransformPosition(clip, Pass.Rows);
    const float3 origin = OffsetDepthSurfaceRay(world, normal, kSurfaceRayBias);

    float ambient = 1.0;
    if (dot(normal, normal) > 0.0)
    {
        const float2 rotation = RaySampleRotation(pixel, 0xda3e39cbu);
        const float3 tangent = RayTangent(normal);
        const float3 bitangent = cross(normal, tangent);
        uint visible = 0;
        const uint rayCount = (uint(Pass.InverseScaleOrRadiance.w) >> 6u) & 31u;
        for (uint i = 0; i < rayCount; ++i)
        {
            // Preserve the existing eight-ray reference pattern. Sixteen rays use
            // a stratified cosine hemisphere, rather than duplicating directions.
            const float3 sample = rayCount <= kAmbientRayCount
                ? kAmbientHemisphere[i * (kAmbientRayCount / rayCount)]
                : kAmbientHemisphere16[i];
            const float2 xy = RotateRaySample(sample.xy, rotation);
            const float3 direction = xy.x * tangent + xy.y * bitangent + sample.z * normal;
            visible += RayIsVisible(origin, direction, kAmbientRayRadius) ? 1u : 0u;
        }
        ambient = AmbientVisibility(visible, rayCount);
    }

    return ambient;
}

float2 TraceShadow(uint2 pixel, float4 surface, float4 clip)
{
    const float3 normal = UnpackNormal(surface.xy);
    const float3 light = Pass.RotationOrLight.xyz;
    const float diffuse = saturate(dot(normal, light));
    const float4 world = TransformPosition(clip, Pass.Rows);
    const float3 origin = OffsetDepthSurfaceRay(world, normal, kSurfaceRayBias);

    float2 visibility = 1.0;
    if (diffuse > 0.0 && any(Pass.InverseScaleOrRadiance.xyz > 0.0))
    {
        const float2 rotation = RaySampleRotation(pixel, 0xc13fa9a9u);
        const uint faceShadowGroup = FaceShadowGroup(surface);
        if (faceShadowGroup != 0)
        {
            // A short, slightly wider cone keeps the bangs readable as a soft patch of shade.
            const float kFaceShadowConeScale = 0.065;
            const float kFaceShadowDistance = 0.16;
            const uint kFaceShadowRayCount = 8;
            const float3 faceTangent = RayTangent(light) * kFaceShadowConeScale;
            const float3 faceBitangent = cross(light, faceTangent);
            uint faceVisible = 0;
            for (uint i = 0; i < kFaceShadowRayCount; ++i)
            {
                const float2 sample = RotateRaySample(kShadowRayDisk[i * (kShadowRayCount / kFaceShadowRayCount)], rotation);
                const float3 direction = normalize(light + sample.x * faceTangent + sample.y * faceBitangent);
                faceVisible += FaceShadowRayIsVisible(origin, direction, kFaceShadowDistance, faceShadowGroup) ? 1u : 0u;
            }
            visibility.y = float(faceVisible) / float(kFaceShadowRayCount);
        }

        const float3 tangent = RayTangent(light) * Pass.RotationOrLight.w;
        const float3 bitangent = cross(light, tangent);
        uint visible = 0;
        const uint rayCount = uint(Pass.InverseScaleOrRadiance.w) & 31u;
        for (uint i = 0; i < rayCount; ++i)
        {
            const float2 sample = RotateRaySample(kShadowRayDisk[i * (kShadowRayCount / rayCount)], rotation);
            const float3 direction = normalize(light + sample.x * tangent + sample.y * bitangent);
            visible += RayIsVisible(origin, direction, 1e20) ? 1u : 0u;
        }
        visibility.x = float(visible) / float(rayCount);
    }
    return visibility;
}

#if LIBE_SHADER_D3D12 && LIBE_SHADER_RAY_QUERY && !LIBE_SHADER_RAY_COMPUTE
bool TraceShadowCenter(float4 surface, float4 clip)
{
    const float3 normal = UnpackNormal(surface.xy);
    const float4 world = TransformPosition(clip, Pass.Rows);
    const float3 origin = OffsetDepthSurfaceRay(world, normal, kSurfaceRayBias);
    return RayIsVisible(origin, Pass.RotationOrLight.xyz, 1e20);
}
#endif
