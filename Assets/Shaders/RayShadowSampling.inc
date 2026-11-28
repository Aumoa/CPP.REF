// Fixed disk samples provide a stable penumbra without a temporal history.
LIBE_RAY_CONSTANT uint kShadowRayCount = 16;
LIBE_RAY_CONSTANT float2 kShadowRayDisk[kShadowRayCount] =
{
    float2(0.000, 0.000), float2(-0.326, -0.406), float2(-0.840, -0.074), float2(-0.696, 0.457),
    float2(-0.203, 0.621), float2(0.087, -0.904), float2(0.451, -0.638), float2(0.866, 0.158),
    float2(0.669, 0.496), float2(0.214, 0.870), float2(-0.525, -0.779), float2(0.281, 0.234),
    float2(-0.439, 0.291), float2(0.228, -0.291), float2(-0.129, -0.681), float2(0.650, -0.223),
};
