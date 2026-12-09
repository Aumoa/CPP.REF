#include "ShaderPlatform.hlsli"
#include "GBuffer.inc"

struct PassConstants
{
    float4 Rows[4];
    float4 RotationOrLight;
    float4 InverseScaleOrRadiance;
    float4 Viewport;
    float4 CameraPosition;
};

LIBE_PUSH_CONSTANT(PassConstants, Pass, 0);

float4 TransformPosition(float4 position, float4 rows[4])
{
    return position.x * rows[0] + position.y * rows[1] + position.z * rows[2] + position.w * rows[3];
}

#if !LIBE_SHADER_RAY_DISPATCH && !LIBE_SHADER_RAY_COMPUTE
float2 UnpackNormalPair(float packed)
{
    const uint bits = uint(packed);
    const uint2 lanes = uint2(bits & 4095u, bits >> 12);
    return float2(int2(lanes ^ 2048u) - 2048) / 2047.0;
}

float3 TransformGeometryNormal(float3 normal)
{
    if (Pass.RotationOrLight.w == 2.0)
    {
        const float3 diagonal = Pass.RotationOrLight.xyz;
        const float2 first = UnpackNormalPair(Pass.InverseScaleOrRadiance.x);
        const float2 second = UnpackNormalPair(Pass.InverseScaleOrRadiance.y);
        const float2 third = UnpackNormalPair(Pass.InverseScaleOrRadiance.z);
        return normal.x * float3(diagonal.x, first) + normal.y * float3(second.x, diagonal.y, second.y) +
            normal.z * float3(third, diagonal.z);
    }

    const float3 scaled = normal * Pass.InverseScaleOrRadiance.xyz;
    const float3 twiceCross = 2.0 * cross(Pass.RotationOrLight.xyz, scaled);
    return scaled + Pass.RotationOrLight.w * twiceCross + cross(Pass.RotationOrLight.xyz, twiceCross);
}

VertexOutput VertexMain(float3 position : POSITION, float3 uv : COLOR, float3 normal : NORMAL)
{
    VertexOutput output =
    {
        TransformPosition(float4(position, 1.0), Pass.Rows),
        uv.xy,
        TransformGeometryNormal(normal),
    };
    return output;
}

float4 PixelMain(VertexOutput input) : SV_Target0
{
    const uint drawFlags = uint(Pass.InverseScaleOrRadiance.w);
    return PackSurface(input.Normal, float3(0.72, 0.22, 0.055), input.Position.z,
        DecodeReflectance(drawFlags), IsSelectedMesh(drawFlags));
}

struct LightingVertexOutput
{
    float4 Position : SV_Position;
    float2 ClipXY : TEXCOORD0;
};

LightingVertexOutput LightingVertex(uint vertexId : SV_VertexID)
{
    const float2 position = float2(vertexId == 1 ? 3.0 : -1.0, vertexId == 2 ? 3.0 : -1.0);
    LightingVertexOutput output =
    {
        float4(position, 0.0, 1.0),
        position,
    };
    return output;
}

#endif

#if LIBE_SHADER_VULKAN && LIBE_SHADER_RAY_DISPATCH
LIBE_BINDING(0, 0) Texture2D<float4> Geometry : register(t1);
#else
LIBE_BINDING(0, 1) Texture2D<float4> Geometry : register(t1);
#endif
#include "Reflections.inc"
#include "ToonLighting.inc"

bool HasShadow()
{
    return (uint(Pass.InverseScaleOrRadiance.w) & 4096u) != 0;
}

bool HasAmbientOcclusion()
{
    return (uint(Pass.InverseScaleOrRadiance.w) & 8192u) != 0;
}

bool HasReflection()
{
    return (uint(Pass.InverseScaleOrRadiance.w) & 16384u) != 0;
}

bool HalfShadowResolution()
{
    return (uint(Pass.InverseScaleOrRadiance.w) & 32u) != 0;
}

bool HalfAmbientResolution()
{
    return (uint(Pass.InverseScaleOrRadiance.w) & 2048u) != 0;
}

bool HasAdaptiveShadow()
{
    return (uint(Pass.InverseScaleOrRadiance.w) & (1u << 20u)) != 0;
}

uint2 VisibilityExtent()
{
    return (uint2(Pass.Viewport.zw) + 1u) / 2u;
}

uint2 VisibilitySurfacePixel(uint2 localPixel)
{
    return uint2(Pass.Viewport.xy) + min(uint2((float2(localPixel) + 0.5) *
        Pass.Viewport.zw / float2(VisibilityExtent())), uint2(Pass.Viewport.zw) - 1u);
}

#if !LIBE_SHADER_RAY_DISPATCH && !LIBE_SHADER_RAY_COMPUTE
float3 ToonViewDirection(float4 world)
{
    return IsPerspectiveView() ? normalize(Pass.CameraPosition.xyz - world.xyz / world.w) : -ReflectionViewForward();
}

float4 LightingPixel(LightingVertexOutput input) : SV_Target0
{
    const float4 surface = Geometry.Load(int3(int2(input.Position.xy), 0));
    if (surface.w < 0.0)
    {
        discard;
    }
    const float3 albedo = UnpackAlbedo(surface.z);
    if (IsUnlitSurface(surface))
    {
        return float4(albedo, 1.0);
    }

    const float4 clip = float4(input.ClipXY, surface.w, 1.0);
    const float3 normal = UnpackNormal(surface.xy);
    if (IsToonFaceSurface(surface))
    {
        return float4(ShadeToonFace(albedo, normal, Pass.RotationOrLight.xyz, Pass.InverseScaleOrRadiance.xyz), 1.0);
    }
    if (IsToonSurface(surface))
    {
        const float3 towardViewer = ToonViewDirection(TransformPosition(clip, Pass.Rows));
        return float4(ShadeToon(albedo, normal, Pass.RotationOrLight.xyz, towardViewer,
            Pass.InverseScaleOrRadiance.xyz, 1.0, ToonLightingParameters(surface)), 1.0);
    }
    const float diffuse = saturate(dot(normal, Pass.RotationOrLight.xyz));
    const float3 base = albedo * (1.0 - UnpackReflectance(surface.xy).y) *
        (0.25 + diffuse * Pass.InverseScaleOrRadiance.xyz);
    const ReflectionSample reflection = PrepareReflection(surface, clip);
    if (!any(reflection.Weight > 0.0))
    {
        return float4(base, 1.0);
    }
    const float3 skyDirection = lerp(reflection.Direction, reflection.Normal, reflection.Roughness * reflection.Roughness);
    return float4(base + reflection.Weight * ReflectionSky(skyDirection), 1.0);
}

#endif

#if !LIBE_SHADER_RAY_DISPATCH && !LIBE_SHADER_RAY_COMPUTE
LIBE_BINDING(0, 0) Texture2D<float2> Visibility : register(t0);
#endif

#if LIBE_SHADER_RAY_QUERY || LIBE_SHADER_RAY_DISPATCH
#include "RayScene.inc"

#include "RayVisibility.inc"
#if LIBE_SHADER_RAY_QUERY && !LIBE_SHADER_RAY_COMPUTE
float2 RayShadowPixel(LightingVertexOutput input) : SV_Target0
{
    const uint2 pixel = HalfShadowResolution()
        ? VisibilitySurfacePixel(uint2(input.Position.xy) - uint2(Pass.Viewport.xy))
        : uint2(input.Position.xy);
    const float4 surface = Geometry.Load(int3(pixel, 0));
    if (surface.w < 0.0 || IsUnlitSurface(surface))
    {
        if (HasAdaptiveShadow())
        {
            return float2(1.0, -1.0);
        }
        discard;
    }
    const float2 clipXY = HalfShadowResolution()
        ? ((float2(pixel) + 0.5 - Pass.Viewport.xy) / Pass.Viewport.zw) * float2(2.0, -2.0) + float2(-1.0, 1.0)
        : input.ClipXY;
    return TraceShadow(pixel, surface, float4(clipXY, surface.w, 1.0));
}

#if LIBE_SHADER_D3D12
float RayShadowRefinementPixel(LightingVertexOutput input) : SV_Target0
{
    const int2 pixel = int2(input.Position.xy);
    const float4 surface = Geometry.Load(int3(pixel, 0));
    if (surface.w < 0.0 || IsUnlitSurface(surface) || IsToonFaceSurface(surface) ||
        dot(UnpackNormal(surface.xy), Pass.RotationOrLight.xyz) <= 0.0 ||
        !any(Pass.InverseScaleOrRadiance.xyz > 0.0))
    {
        return -1.0;
    }

    const int2 origin = int2(Pass.Viewport.xy);
    const int2 extent = int2(VisibilityExtent());
    const int2 center = int2((float2(pixel - origin) + 0.5) * float2(extent) / Pass.Viewport.zw);
    float low = 1.0;
    float high = 0.0;
    bool missing = false;
    // Include a two-full-pixel halo so the bilateral resolve can use nearby refined samples.
    [unroll]
    for (int y = -1; y <= 1; ++y)
    {
        [unroll]
        for (int x = -1; x <= 1; ++x)
        {
            const int2 tap = clamp(center + int2(x, y), int2(0, 0), extent - 1);
            const float2 sample = Visibility.Load(int3(origin + tap, 0));
            low = min(low, sample.y >= 0.0 ? sample.x : 1.0);
            high = max(high, sample.y >= 0.0 ? sample.x : 0.0);
            missing = missing || sample.y < 0.0;
        }
    }
    const float4 clip = float4(input.ClipXY, surface.w, 1.0);
    bool refine = high > low || missing;
    if (!refine && (low == 0.0 || high == 1.0))
    {
        const bool expectedVisible = high == 1.0;
        refine = TraceShadowCenter(surface, clip) != expectedVisible;
    }
    if (!refine)
    {
        return -1.0;
    }

    // Half resolution already traced the same sixteen directions at this exact receiver.
    [branch]
    if (all(int2(VisibilitySurfacePixel(uint2(center))) == pixel))
    {
        return Visibility.Load(int3(origin + center, 0)).x;
    }
    return TraceShadow(pixel, surface, clip).x;
}
#endif

float2 RayAmbientOcclusionPixel(LightingVertexOutput input) : SV_Target0
{
    const uint2 pixel = HalfAmbientResolution()
        ? VisibilitySurfacePixel(uint2(input.Position.xy) - uint2(Pass.Viewport.xy))
        : uint2(input.Position.xy);
    const float4 surface = Geometry.Load(int3(pixel, 0));
    if (surface.w < 0.0 || IsUnlitSurface(surface))
    {
        discard;
    }
    const float2 clipXY = HalfAmbientResolution()
        ? ((float2(pixel) + 0.5 - Pass.Viewport.xy) / Pass.Viewport.zw) * float2(2.0, -2.0) + float2(-1.0, 1.0)
        : input.ClipXY;
    return TraceAmbientOcclusion(pixel, surface, float4(clipXY, surface.w, 1.0)).xx;
}
#endif
#endif

#if !LIBE_SHADER_RAY_DISPATCH && !LIBE_SHADER_RAY_COMPUTE
LIBE_BINDING(0, 3) Texture2D<float2> AmbientOcclusion : register(t5);
#if LIBE_SHADER_D3D12
Texture2D<float> ShadowRefinement : register(t7);
#endif
typedef Texture2D<float2> VisibilityTexture;
typedef Texture2D<float4> GeometryTexture;
// The third channel tracks the filter weight that still needs a half-resolution shadow.
float3 ReadVisibility(VisibilityTexture texture, VisibilityTexture ambient, int2 pixel, bool refineShadow, uint faceShadowGroup)
{
    const uint shadowChannel = faceShadowGroup != 0 ? 1u : 0u;
    float shadow = !HasShadow() || HalfShadowResolution() ? 1.0 : texture.Load(int3(pixel, 0))[shadowChannel];
    float missingShadow = 0.0;
#if LIBE_SHADER_D3D12
    if (refineShadow)
    {
        const float refined = ShadowRefinement.Load(int3(pixel, 0));
        shadow = max(refined, 0.0);
        missingShadow = refined < 0.0 ? 1.0 : 0.0;
    }
#endif
    return float3(shadow, faceShadowGroup != 0 || !HasAmbientOcclusion() || HalfAmbientResolution()
        ? 1.0 : ambient.Load(int3(pixel, 0)).x,
        missingShadow);
}
float4 ReadGeometry(GeometryTexture texture, int2 pixel)
{
    return texture.Load(int3(pixel, 0));
}

#include "RayVisibilityFilter.inc"

float2 ReadHalfVisibility(int2 tap, uint faceShadowGroup)
{
    const int3 location = int3(int2(Pass.Viewport.xy) + tap, 0);
    const uint shadowChannel = faceShadowGroup != 0 ? 1u : 0u;
    return float2(HasShadow() && HalfShadowResolution() ? Visibility.Load(location)[shadowChannel] : 1.0,
        faceShadowGroup == 0 && HasAmbientOcclusion() && HalfAmbientResolution() ? AmbientOcclusion.Load(location).x : 1.0);
}

// Joint bilateral reconstruction: low-resolution visibility, full-resolution geometry.
// Shadow and AO share geometry reconstruction, with independent spatial weights.
// AO averages a wider neighborhood on the same surface to reduce sampling noise.
// Keep a best geometry match independently of the strict interpolation thresholds.
bool ReadVisibilityCandidate(int2 tap, int2 extent, int2 pixel, float depth, float3 normal, VisibilityPlane plane,
    uint faceShadowGroup, out float2 sampleVisibility, out float normalAgreement, out float planeGap)
{
    sampleVisibility = 0.0;
    normalAgreement = 0.0;
    planeGap = 0.0;
    if (any(tap < 0) || any(tap >= extent))
    {
        return false;
    }
    const int2 source = int2(VisibilitySurfacePixel(uint2(tap)));
    const float4 surface = Geometry.Load(int3(source, 0));
    if (surface.w < 0.0 || IsUnlitSurface(surface) || (faceShadowGroup != 0 && FaceShadowGroup(surface) != faceShadowGroup))
    {
        return false;
    }
    normalAgreement = saturate(dot(normal, UnpackNormal(surface.xy)));
    planeGap = VisibilityPlaneGap(plane, float3(source - pixel, surface.w - depth));
    sampleVisibility = ReadHalfVisibility(tap, faceShadowGroup);
    return true;
}

float2 UpsampleVisibility(int2 pixel, float depth, float3 normal, VisibilityPlane plane, uint faceShadowGroup)
{
    const int2 extent = int2(VisibilityExtent());
    const float2 samplePosition = (float2(pixel) + 0.5 - Pass.Viewport.xy) *
        float2(extent) / Pass.Viewport.zw - 0.5;
    const int2 base = int2(floor(samplePosition));
    float2 visibility = 0.0;
    float2 weightSum = 0.0;
    const bool sampleAmbient = faceShadowGroup == 0 && HalfAmbientResolution();
    const int first = sampleAmbient ? -2 : -1;
    const int last = sampleAmbient ? 3 : 2;
    for (int y = first; y <= last; ++y)
    {
        for (int x = first; x <= last; ++x)
        {
            const int2 tap = base + int2(x, y);
            const float2 distance = abs(float2(tap) - samplePosition);
            const float2 radius = float2(1.5, 2.5);
            const float2 spatial = max(0.0, radius - distance.x) * max(0.0, radius - distance.y);
            if (all(spatial <= 0.0))
            {
                continue;
            }
            float2 sampleVisibility;
            float agreement;
            float gap;
            if (!ReadVisibilityCandidate(tap, extent, pixel, depth, normal, plane, faceShadowGroup,
                sampleVisibility, agreement, gap))
            {
                continue;
            }
            const float2 weight = spatial * saturate((agreement - 0.95) * 20.0) * saturate(1.0 - gap * 25.0);
            visibility += sampleVisibility * weight;
            weightSum += weight;
        }
    }
    if (all(weightSum > 0.0))
    {
        return visibility / weightSum;
    }

    // Only rejected pixels pay for the wider search. Rank valid geometry instead of
    // interpreting a missing interpolation sample as fully lit. No new rays are traced.
    float bestScore = 1e30;
    const int2 nearest = clamp(int2(round(samplePosition)), int2(0, 0), extent - 1);
    float2 bestVisibility = faceShadowGroup == 0 ? ReadHalfVisibility(nearest, 0) : float2(1.0, 1.0);
    for (int y = -3; y <= 3; ++y)
    {
        for (int x = -3; x <= 3; ++x)
        {
            const int2 tap = nearest + int2(x, y);
            float2 sampleVisibility;
            float agreement;
            float gap;
            if (!ReadVisibilityCandidate(tap, extent, pixel, depth, normal, plane, faceShadowGroup,
                sampleVisibility, agreement, gap))
            {
                continue;
            }
            const float2 delta = float2(tap) - samplePosition;
            const float score = gap * 25.0 + (1.0 - agreement) * 20.0 + dot(delta, delta) * 0.01;
            if (score < bestScore)
            {
                bestScore = score;
                bestVisibility = sampleVisibility;
            }
        }
    }
    return float2(weightSum.x > 0.0 ? visibility.x / weightSum.x : bestVisibility.x,
        weightSum.y > 0.0 ? visibility.y / weightSum.y : bestVisibility.y);
}


float3 ShadeLitSurface(int2 pixel, float4 surface, float4 clip, bool adaptive)
{
    const float3 normal = UnpackNormal(surface.xy);
    const float3 albedo = UnpackAlbedo(surface.z);
    const bool isToonFace = IsToonFaceSurface(surface);
    const uint faceShadowGroup = FaceShadowGroup(surface);
    if (isToonFace && faceShadowGroup == 0)
    {
        return ShadeToonFace(albedo, normal, Pass.RotationOrLight.xyz, Pass.InverseScaleOrRadiance.xyz);
    }

    const float4 world = TransformPosition(clip, Pass.Rows);
    const VisibilityPlane plane = MakeVisibilityPlane(world, normal, Pass.Viewport, Pass.Rows[0], Pass.Rows[1], Pass.Rows[2]);
#if LIBE_SHADER_D3D12
    const bool refineShadow = adaptive && !isToonFace ? ShadowRefinement.Load(int3(pixel, 0)) >= 0.0 : false;
#else
    const bool refineShadow = false;
#endif
    float3 filtered = float3(1.0, 1.0, 0.0);
    if (refineShadow || (HasShadow() && !HalfShadowResolution()) ||
        (!isToonFace && HasAmbientOcclusion() && !HalfAmbientResolution()))
    {
        filtered = FilterRayVisibility(Visibility, AmbientOcclusion, Geometry, pixel, Pass.Viewport, surface.w, normal,
            plane, refineShadow, faceShadowGroup);
    }

    float2 visibility = filtered.xy;
    const bool reconstructShadow = HasShadow() && HalfShadowResolution() && (!refineShadow || filtered.z > 0.0);
    const bool reconstructAmbient = !isToonFace && HasAmbientOcclusion() && HalfAmbientResolution();
    if (reconstructShadow || reconstructAmbient)
    {
        const float2 reconstructed = UpsampleVisibility(pixel, surface.w, normal, plane, faceShadowGroup);
        if (reconstructShadow)
        {
            visibility.x = refineShadow ? filtered.x + filtered.z * reconstructed.x : reconstructed.x;
        }
        if (reconstructAmbient)
        {
            visibility.y = reconstructed.y;
        }
    }
    visibility.x = HasShadow() ? visibility.x : 1.0;
    visibility.y = HasAmbientOcclusion() ? visibility.y : 1.0;
    if (isToonFace)
    {
        return ShadeToonFace(albedo, normal, Pass.RotationOrLight.xyz, Pass.InverseScaleOrRadiance.xyz, visibility.x);
    }
    if (IsToonSurface(surface))
    {
        return ShadeToon(albedo, normal, Pass.RotationOrLight.xyz, ToonViewDirection(world),
            Pass.InverseScaleOrRadiance.xyz, visibility, ToonLightingParameters(surface));
    }
    const float diffuse = saturate(dot(normal, Pass.RotationOrLight.xyz));
    return albedo * (1.0 - UnpackReflectance(surface.xy).y) *
        (0.25 * visibility.y + diffuse * visibility.x * Pass.InverseScaleOrRadiance.xyz);
}
#endif

#if LIBE_SHADER_RAY_QUERY || LIBE_SHADER_RAY_DISPATCH
#include "RayReflections.inc"
#include "RayTransparency.inc"
#endif

#if LIBE_SHADER_RAY_QUERY && !LIBE_SHADER_RAY_COMPUTE
float4 RayTransparencyPixel(LightingVertexOutput input) : SV_Target0
{
    return TraceTransparency(uint2(input.Position.xy));
}

float4 RayReflectionPixel(LightingVertexOutput input) : SV_Target0
{
    const uint2 pixel = uint2(input.Position.xy);
    const float4 surface = Geometry.Load(int3(pixel, 0));
    if (surface.w < 0.0 || IsUnlitSurface(surface))
    {
        discard;
    }
    return float4(TraceReflection(pixel, surface, float4(input.ClipXY, surface.w, 1.0)), 0.0);
}
#endif

#if LIBE_SHADER_RAY_DISPATCH || LIBE_SHADER_RAY_COMPUTE
LIBE_BINDING(3, 0) RWTexture2D<float4> RayOutput : register(u0);

void WriteTransparency(uint2 localPixel)
{
    const uint2 pixel = uint2(Pass.Viewport.xy) + localPixel;
    RayOutput[pixel] = TraceTransparency(pixel);
}

void WriteRayEffect(uint2 localPixel, uint effect)
{
    const bool halfVisibility = (effect == 0 && HalfShadowResolution()) ||
        (effect == 1 && HalfAmbientResolution());
    const uint2 outputPixel = uint2(Pass.Viewport.xy) + localPixel;
    const uint2 pixel = halfVisibility ? VisibilitySurfacePixel(localPixel) : outputPixel;
    const float2 extent = halfVisibility ? float2(VisibilityExtent()) : Pass.Viewport.zw;
    const float4 surface = Geometry.Load(int3(pixel, 0));
    float4 result = 0.0;
    if (surface.w >= 0.0 && !IsUnlitSurface(surface))
    {
        const float2 clipXY = ((halfVisibility ? (float2(pixel) + 0.5 - Pass.Viewport.xy) / Pass.Viewport.zw
            : (float2(localPixel) + 0.5) / extent)) * float2(2.0, -2.0) + float2(-1.0, 1.0);
        const float4 clip = float4(clipXY, surface.w, 1.0);
        if (effect == 0)
        {
            result.xy = TraceShadow(pixel, surface, clip);
        }
        else if (effect == 1)
        {
            result.xy = TraceAmbientOcclusion(pixel, surface, clip).xx;
        }
        else
        {
            result.rgb = TraceReflection(pixel, surface, clip);
        }
    }
    RayOutput[outputPixel] = result;
}
#if LIBE_SHADER_RAY_DISPATCH
[shader("raygeneration")]
void TransparencyRayGen()
{
    WriteTransparency(DispatchRaysIndex().xy + uint2(0, uint(Pass.CameraPosition.w)));
}

[shader("raygeneration")]
void ShadowRayGen()
{
    WriteRayEffect(DispatchRaysIndex().xy + uint2(0, uint(Pass.CameraPosition.w)), 0);
}

[shader("raygeneration")]
void AmbientOcclusionRayGen()
{
    WriteRayEffect(DispatchRaysIndex().xy + uint2(0, uint(Pass.CameraPosition.w)), 1);
}

[shader("raygeneration")]
void ReflectionRayGen()
{
    WriteRayEffect(DispatchRaysIndex().xy + uint2(0, uint(Pass.CameraPosition.w)), 2);
}
#else
[numthreads(8, 8, 1)]
void TransparencyCompute(uint3 threadId : SV_DispatchThreadID)
{
    if (all(threadId.xy < uint2(Pass.Viewport.zw)))
    {
        WriteTransparency(threadId.xy);
    }
}

[numthreads(8, 8, 1)]
void ShadowCompute(uint3 threadId : SV_DispatchThreadID)
{
    const uint2 extent = HalfShadowResolution() ? VisibilityExtent() : uint2(Pass.Viewport.zw);
    if (all(threadId.xy < extent))
    {
        WriteRayEffect(threadId.xy, 0);
    }
}

[numthreads(8, 8, 1)]
void AmbientOcclusionCompute(uint3 threadId : SV_DispatchThreadID)
{
    const uint2 extent = HalfAmbientResolution() ? VisibilityExtent() : uint2(Pass.Viewport.zw);
    if (all(threadId.xy < extent))
    {
        WriteRayEffect(threadId.xy, 1);
    }
}

[numthreads(8, 8, 1)]
void ReflectionCompute(uint3 threadId : SV_DispatchThreadID)
{
    if (all(threadId.xy < uint2(Pass.Viewport.zw)))
    {
        WriteRayEffect(threadId.xy, 2);
    }
}
#endif
#endif

#if !LIBE_SHADER_RAY_DISPATCH && !LIBE_SHADER_RAY_COMPUTE
LIBE_BINDING(0, 0) Texture2D<float4> Transparency : register(t0);

float4 TransparencyCompositePixel(LightingVertexOutput input) : SV_Target0
{
    const float4 color = Transparency.Load(int3(int2(input.Position.xy), 0));
    return float4(color.rgb / max(color.a, 1e-8), color.a);
}

LIBE_BINDING(0, 2) Texture2D<float4> RayReflections : register(t4);

float3 ResolveReflection(int2 pixel, float4 surface, float4 clip)
{
    const float3 center = RayReflections.Load(int3(pixel, 0)).rgb;
    const float2 reflectance = UnpackReflectance(surface.xy);
    if (surface.x < 0.0 || reflectance.x <= kGlossyReflectionStart || reflectance.x >= 0.70)
    {
        return center;
    }

    const float3 normal = UnpackNormal(surface.xy);
    const float3 albedo = UnpackAlbedo(surface.z);
    const float4 world = TransformPosition(clip, Pass.Rows);
    const float3 position = world.xyz / world.w;
    const float4 stepX = Pass.Rows[0] * (2.0 / Pass.Viewport.z);
    const float4 stepY = Pass.Rows[1] * (-2.0 / Pass.Viewport.w);
    const int2 first = int2(Pass.Viewport.xy);
    const int2 end = first + int2(Pass.Viewport.zw);
    float3 reflection = center * 9.0;
    float total = 9.0;

    // A receiver-space bilateral filter smooths the stochastic rays without
    // borrowing reflections from a neighboring surface or a different view.
    for (int y = -2; y <= 2; ++y)
    {
        for (int x = -2; x <= 2; ++x)
        {
            const int2 tap = pixel + int2(x, y);
            if ((x == 0 && y == 0) || any(tap < first) || any(tap >= end))
            {
                continue;
            }
            const float4 neighbor = Geometry.Load(int3(tap, 0));
            if (neighbor.w < 0.0 || neighbor.x < 0.0 || IsToonSurface(neighbor))
            {
                continue;
            }
            const float2 tapReflectance = UnpackReflectance(neighbor.xy);
            const float2 difference = abs(reflectance - tapReflectance);
            const float normalWeight = saturate((dot(normal, UnpackNormal(neighbor.xy)) - 0.95) * 20.0);
            const float materialWeight = saturate(1.0 - 24.0 * max(difference.x, difference.y));
            const float3 colorDifference = abs(albedo - UnpackAlbedo(neighbor.z));
            const float colorWeight = saturate(1.0 - reflectance.y * 8.0 *
                max(max(colorDifference.r, colorDifference.g), colorDifference.b));
            const float4 tapWorld = world + stepX * float(x) + stepY * float(y) + Pass.Rows[2] * (neighbor.w - surface.w);
            const float planeGap = abs(dot(normal, tapWorld.xyz / tapWorld.w - position));
            const float weight = float((3 - abs(x)) * (3 - abs(y))) *
                normalWeight * materialWeight * colorWeight * saturate(1.0 - planeGap * 25.0);
            reflection += RayReflections.Load(int3(tap, 0)).rgb * weight;
            total += weight;
        }
    }
    return lerp(center, reflection / total, smoothstep(kGlossyReflectionStart, 0.25, reflectance.x));
}

bool IsSelectionEdge(int2 pixel, float4 surface)
{
    if (surface.z < 0.0)
    {
        return false;
    }

    const int2 first = int2(Pass.Viewport.xy);
    const int2 last = first + int2(Pass.Viewport.zw) - 1;
    const float depth = surface.w < 0.0 ? 1.0 : surface.w;
    const int2 offsets[] =
    {
        int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1),
        int2(-1, -1), int2(1, -1), int2(-1, 1), int2(1, 1),
        int2(-2, 0), int2(2, 0), int2(0, -2), int2(0, 2),
    };
    for (uint index = 0; index < 12; ++index)
    {
        const int2 tap = clamp(pixel + offsets[index], first, last);
        const float2 neighbor = Geometry.Load(int3(tap, 0)).zw;
        if (neighbor.x < 0.0 && neighbor.y >= 0.0 && neighbor.y <= depth)
        {
            return true;
        }
    }
    return false;
}

float4 SelectionOutlinePixel(LightingVertexOutput input) : SV_Target0
{
    const int2 pixel = int2(input.Position.xy);
    const float4 surface = ReadGeometry(Geometry, pixel);
    if (!IsSelectionEdge(pixel, surface))
    {
        discard;
    }
    return float4(1.0, 0.45, 0.025, 1.0);
}

bool IsToonSilhouette(int2 pixel, float depth)
{
    const int2 first = int2(Pass.Viewport.xy);
    const int2 last = first + int2(Pass.Viewport.zw) - 1;
    const int2 offsets[] = {int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1)};
    for (uint index = 0; index < 4; ++index)
    {
        const int2 tap = clamp(pixel + offsets[index], first, last);
        const float4 neighbor = ReadGeometry(Geometry, tap);
        if (neighbor.w < 0.0 || (!IsToonSurface(neighbor) && neighbor.w > depth + 4e-6))
        {
            return true;
        }
    }
    return false;
}

bool IsToonOutlineEdge(int2 pixel, int2 offset, int2 first, int2 last, float4 surface)
{
    const float4 neighbor = ReadGeometry(Geometry, clamp(pixel + offset, first, last));
    if (neighbor.w < 0.0)
    {
        return true;
    }
    const bool isFace = IsToonFaceSurface(surface);
    const bool neighborIsFace = IsToonFaceSurface(neighbor);
    if (neighbor.w <= surface.w || (isFace && neighborIsFace))
    {
        return false;
    }

    // Device depth is affine on a triangle. Subtract the inward slope so a
    // smooth, steep surface doesn't turn into a line across the model.
    const float inwardDepth = ReadGeometry(Geometry, clamp(pixel - offset, first, last)).w;
    const float slope = inwardDepth >= 0.0 ? max(surface.w - inwardDepth, 0.0) : 0.0;
    const float depthStep = neighbor.w - surface.w - slope;
    // Keep shallow eye intersections clean while letting the bangs outline over
    // the forehead and the face outline in front of the neck and clothes.
    float threshold = 0.012;
    if (neighborIsFace)
    {
        threshold = IsToonFaceOccluder(surface) ? 0.003 : 0.025;
    }
    else if (isFace)
    {
        threshold = IsToonSurface(neighbor) ? 0.018 : 0.04;
    }
    if (IsPerspectiveView())
    {
        const float zSlope = Pass.Rows[2].w;
        const float nearInverseDepth = surface.w * zSlope + Pass.Rows[3].w;
        const float farInverseDepth = neighbor.w * zSlope + Pass.Rows[3].w;
        // Convert the depth step to view units and also keep a relative floor at a distance.
        return depthStep * abs(zSlope) >
            threshold * max(nearInverseDepth, 1.0) * farInverseDepth;
    }
    return depthStep * length(Pass.Rows[2].xyz) > threshold;
}

float ToonOutlineCoverage(int2 pixel, float4 surface, float width)
{
    const int2 first = int2(Pass.Viewport.xy);
    const int2 last = first + int2(Pass.Viewport.zw) - 1;
    float coverage = 0.0;
    // Walk outwards and stop once the remaining taps cannot increase coverage.
    for (int step = 1; step <= int(ceil(width)); ++step)
    {
        const float axial = saturate(width + 1.0 - float(step));
        if (axial <= coverage)
        {
            break;
        }
        const int2 offsets[] =
        {
            int2(-step, 0), int2(step, 0), int2(0, -step), int2(0, step),
        };
        for (uint index = 0; index < 4; ++index)
        {
            if (IsToonOutlineEdge(pixel, offsets[index], first, last, surface))
            {
                return axial;
            }
        }
        const float diagonal = saturate(width + 1.0 - float(step) * 1.41421356);
        if (diagonal > coverage)
        {
            for (uint index = 0; index < 4; ++index)
            {
                const int2 offset = int2((index & 1) ? step : -step, (index & 2) ? step : -step);
                if (IsToonOutlineEdge(pixel, offset, first, last, surface))
                {
                    coverage = diagonal;
                    break;
                }
            }
        }
    }
    return coverage;
}

float3 ToonOutlineColor()
{
    const uint packed = uint(Pass.CameraPosition.w);
    const float3 srgb = float3((packed >> 16) & 255u, (packed >> 8) & 255u, packed & 255u) / 255.0;
    return lerp(srgb / 12.92, pow((srgb + 0.055) / 1.055, 2.4), step(0.04045, srgb));
}

float4 CompositeSurface(LightingVertexOutput input, bool adaptive)
{
    const int2 pixel = int2(input.Position.xy);
    const float4 surface = ReadGeometry(Geometry, pixel);
    if (surface.w < 0.0)
    {
        discard;
    }
    if (IsUnlitSurface(surface))
    {
        return float4(UnpackAlbedo(surface.z), 1.0);
    }

    const float4 clip = float4(input.ClipXY, surface.w, 1.0);
    const float3 base = ShadeLitSurface(pixel, surface, clip, adaptive);
    if (IsToonSurface(surface))
    {
        const uint flags = uint(Pass.InverseScaleOrRadiance.w);
        if ((flags & (1u << 15u)) != 0)
        {
            return float4(IsToonSilhouette(pixel, surface.w) ? base * 0.38 : base, 1.0);
        }
        const float width = float((flags >> 16u) & 15u) * 0.5;
        if (width > 0.0)
        {
            // The group reaches full scale at 180 px, reaches its thinnest
            // stroke at 54 px, and fades out over the last 36 px.
            const float size = ToonOutlineProjectedSize(surface);
            const float opacity = smoothstep(0.1, 0.3, size);
            if (opacity > 0.0)
            {
                const float scaledWidth = lerp(0.5, width, smoothstep(0.3, 1.0, size));
                const float coverage = ToonOutlineCoverage(pixel, surface, scaledWidth) * opacity;
                if (coverage > 0.0)
                {
                    return float4(lerp(base, ToonOutlineColor(), coverage), 1.0);
                }
            }
        }
        return float4(base, 1.0);
    }
    const float3 reflection = HasReflection() ? ResolveReflection(pixel, surface, clip) : 0.0;
    return float4(base + reflection, 1.0);
}

float4 CompositePixel(LightingVertexOutput input) : SV_Target0
{
    return CompositeSurface(input, false);
}

#if LIBE_SHADER_D3D12
float4 AdaptiveCompositePixel(LightingVertexOutput input) : SV_Target0
{
    return CompositeSurface(input, true);
}
#endif
#endif

#include "ScreenEffects.inc"
