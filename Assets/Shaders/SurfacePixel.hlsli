#include "ShaderPlatform.hlsli"
#include "GBuffer.inc"

struct SurfaceDrawConstants
{
    float4 Geometry[6];
    float4 Properties[2];
};

LIBE_PUSH_CONSTANT(SurfaceDrawConstants, SurfaceDraw, 0);

#if LIBE_SURFACE_BASE_COLOR_TEXTURE
LIBE_BINDING(0, 0) Texture2D<float4> BaseColorTexture : register(t0);
LIBE_BINDING(1, 0) SamplerState BaseColorSampler : register(s0);
#endif

#if LIBE_SURFACE_TRANSLUCENT
#if !LIBE_SAMPLE_OPAQUE_SCENE
LIBE_BINDING(0, 1) Texture2D<float4> OpaqueGeometry : register(t1);
#endif

float4 TranslucentPixel(VertexOutput input) : SV_Target0
{
    const float opaqueDepth = OpaqueGeometry.Load(int3(int2(input.Position.xy), 0)).w;
    if (opaqueDepth >= 0.0 && input.Position.z >= opaqueDepth)
    {
        discard;
    }
    SurfaceInput surfaceInput = MakeSurfaceInput(NormalizeSurfaceNormal(input.Normal), input.Uv);
#if LIBE_SAMPLE_OPAQUE_SCENE
    const uint2 packed = asuint(SurfaceDraw.Geometry[5].xy);
    const float4 viewport = float4(packed & 32767u, packed >> 15u);
    const float3 projection = float3(SurfaceDraw.Geometry[5].zw, abs(SurfaceDraw.Geometry[4].w) - 3.0);
    surfaceInput.SceneRight = float3(SurfaceDraw.Geometry[0].w, SurfaceDraw.Geometry[1].w, SurfaceDraw.Geometry[2].w);
    surfaceInput.SceneUp = SurfaceDraw.Geometry[4].xyz;
    surfaceInput.ReflectionsEnabled = uint(SurfaceDraw.Geometry[4].w > 0.0);
    surfaceInput.SceneViewport = viewport;
    surfaceInput.DepthProjection = projection;
    surfaceInput.ScreenUv = (input.Position.xy - viewport.xy) / viewport.zw;
    surfaceInput.SurfaceDepth = LinearSurfaceDepth(input.Position.z, projection);
#endif
    const MaterialParameters material = ReadMaterialParameters(SurfaceDraw.Properties);
    float4 color = LIBE_SURFACE_ENTRY(surfaceInput, material);
#if LIBE_SURFACE_BASE_COLOR_TEXTURE
    const float2 imageUv = float2(input.Uv.x, 1.0 - input.Uv.y);
    color *= BaseColorTexture.Sample(BaseColorSampler, imageUv);
#endif
#if LIBE_SAMPLE_OPAQUE_SCENE
    return float4(color.rgb, saturate(color.a));
#else
    return saturate(color);
#endif
}
#else
float4 GBufferPixel(VertexOutput input) : SV_Target0
{
    const SurfaceInput surfaceInput = MakeSurfaceInput(NormalizeSurfaceNormal(input.Normal), input.Uv);
    const MaterialParameters material = ReadMaterialParameters(SurfaceDraw.Properties);
    SurfaceOutput surface = LIBE_SURFACE_ENTRY(surfaceInput, material);
#if LIBE_SURFACE_BASE_COLOR_TEXTURE
    const float2 imageUv = float2(input.Uv.x, 1.0 - input.Uv.y);
    surface.BaseColor *= BaseColorTexture.Sample(BaseColorSampler, imageUv).rgb;
#endif
    const uint drawFlags = uint(SurfaceDraw.Geometry[5].w);
    const bool selected = IsSelectedMesh(drawFlags);
#if LIBE_SURFACE_UNLIT
    return PackUnlitSurface(surface.BaseColor, input.Position.z, selected);
#else
    const float2 defaults = DecodeReflectance(drawFlags);
#if defined(LIBE_SURFACE_REFLECTION_ENTRY)
    const float2 reflectance = LIBE_SURFACE_REFLECTION_ENTRY(surfaceInput, material, defaults);
#else
    const float2 reflectance = defaults;
#endif
#if LIBE_WITH_TOON_RENDERING
    const uint outlineSizeDeficit = (drawFlags >> kOutlineSizeDeficitShift) & kOutlineSizeDeficitMask;
#if defined(LIBE_SURFACE_TOON_SHADOW_STRENGTH)
    const float toonShadowStrength = LIBE_SURFACE_TOON_SHADOW_STRENGTH;
#else
    const float toonShadowStrength = -1.0;
#endif
    return PackSurface(surface.WorldNormal, surface.BaseColor, input.Position.z, reflectance, selected,
        LIBE_SURFACE_MODEL, outlineSizeDeficit, drawFlags & kFaceShadowGroupMask, LIBE_SURFACE_CASTS_FACE_SHADOW,
        toonShadowStrength, LIBE_SURFACE_TOON_LIGHT_FEATHER);
#else
    return PackSurface(surface.WorldNormal, surface.BaseColor, input.Position.z, reflectance, selected);
#endif
#endif
}
#endif
