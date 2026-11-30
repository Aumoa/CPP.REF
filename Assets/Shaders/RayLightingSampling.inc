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
LIBE_RAY_CONSTANT float3 kAmbientHemisphere16[16] =
{
    float3(0.176777, 0.000000, 0.984251),
    float3(-0.225772, 0.206826, 0.951972),
    float3(0.034558, -0.393771, 0.918559),
    float3(0.284571, 0.371173, 0.883883),
    float3(-0.522223, -0.092374, 0.847791),
    float3(0.494695, -0.314685, 0.810093),
    float3(-0.165466, 0.615525, 0.770552),
    float3(-0.315561, -0.607594, 0.728869),
    float3(0.684642, 0.250030, 0.684653),
    float3(-0.712256, 0.294009, 0.637377),
    float3(0.343354, -0.733729, 0.586302),
    float3(0.253730, 0.808932, 0.530330),
    float3(-0.764746, -0.443186, 0.467707),
    float3(0.897134, -0.197232, 0.395285),
    float3(-0.547507, 0.778772, 0.306186),
    float3(-0.126487, -0.976090, 0.176777),
};
LIBE_RAY_CONSTANT float kAmbientRayRadius = 1.0;
LIBE_RAY_CONSTANT float kAmbientOcclusionStrength = 0.8;
LIBE_RAY_CONSTANT float kSurfaceRayBias = 0.001;

float3 RayTangent(float3 axis)
{
    const float3 up = abs(axis.y) < 0.95 ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
    return normalize(cross(up, axis));
}

float AmbientVisibility(uint visible, uint rayCount)
{
    const float occluded = 1.0 - float(visible) / float(rayCount);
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
