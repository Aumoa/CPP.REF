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
    const float facingLight = dot(normal, light);
    const uint faceShadowGroup = FaceShadowGroup(surface);
    if (!any(Pass.InverseScaleOrRadiance.xyz > 0.0) || (facingLight <= 0.0 && faceShadowGroup == 0))
    {
        return 1.0;
    }

    const float4 world = TransformPosition(clip, Pass.Rows);
    const float3 origin = OffsetDepthSurfaceRay(world, normal, kSurfaceRayBias);
    const float2 rotation = RaySampleRotation(pixel, 0xc13fa9a9u);

    float2 visibility = 1.0;
    if (faceShadowGroup != 0)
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
        visibility.y = float(faceVisible) / float(kFaceShadowRayCount);
    }

    if (facingLight > 0.0)
    {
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
