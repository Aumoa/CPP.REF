// A per-pixel rotation of these samples breaks up overlapping silhouettes.
LIBE_RAY_CONSTANT uint kShadowRayCount = 16;
LIBE_RAY_CONSTANT float2 kShadowRayDisk[kShadowRayCount] =
{
    float2(0.000, 0.000), float2(-0.326, -0.406), float2(-0.840, -0.074), float2(-0.696, 0.457),
    float2(-0.203, 0.621), float2(0.087, -0.904), float2(0.451, -0.638), float2(0.866, 0.158),
    float2(0.669, 0.496), float2(0.214, 0.870), float2(-0.525, -0.779), float2(0.281, 0.234),
    float2(-0.439, 0.291), float2(0.228, -0.291), float2(-0.129, -0.681), float2(0.650, -0.223),
};

// Fixed cosine-weighted directions in the surface's tangent space.
LIBE_RAY_CONSTANT uint kAmbientRayCount = 8;
LIBE_RAY_CONSTANT float3 kAmbientHemisphere[kAmbientRayCount] =
{
    float3(0.250000, 0.000000, 0.968246),
    float3(-0.319290, 0.292496, 0.901388),
    float3(0.048872, -0.556877, 0.829156),
    float3(0.402444, 0.524918, 0.750000),
    float3(-0.738535, -0.130636, 0.661438),
    float3(0.699605, -0.445031, 0.559017),
    float3(-0.234004, 0.870484, 0.433013),
    float3(-0.446271, -0.859268, 0.250000),
};
LIBE_RAY_CONSTANT float kAmbientRayRadius = 1.0;
LIBE_RAY_CONSTANT float kAmbientOcclusionStrength = 0.8;
LIBE_RAY_CONSTANT float kSurfaceRayBias = 0.001;

float3 RayTangent(float3 axis)
{
    const float3 up = abs(axis.y) < 0.95 ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
    return normalize(cross(up, axis));
}

float AmbientVisibility(uint visible)
{
    const float occluded = 1.0 - float(visible) / float(kAmbientRayCount);
    return 1.0 - kAmbientOcclusionStrength * occluded;
}

float2 RaySampleRotation(uint2 pixel, uint salt)
{
    uint hash = pixel.x * 0x9e3779b9u ^ pixel.y * 0x85ebca6bu ^ salt;
    hash ^= hash >> 16u;
    hash *= 0x7feb352du;
    hash ^= hash >> 15u;
    hash *= 0x846ca68bu;
    hash ^= hash >> 16u;
    const float angle = float(hash & 0xffffu) * (6.28318530718 / 65536.0);
    return float2(cos(angle), sin(angle));
}

float2 RotateRaySample(float2 value, float2 rotation)
{
    return float2(rotation.x * value.x - rotation.y * value.y, rotation.y * value.x + rotation.x * value.y);
}
