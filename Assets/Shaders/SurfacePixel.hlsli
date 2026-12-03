#include "ShaderPlatform.hlsli"
#include "GBuffer.inc"

struct SurfaceDrawConstants
{
    float4 Geometry[6];
    float4 Properties[2];
};

LIBE_PUSH_CONSTANT(SurfaceDrawConstants, SurfaceDraw, 0);

float4 GBufferPixel(VertexOutput input) : SV_Target0
{
    const SurfaceInput surfaceInput = {NormalizeSurfaceNormal(input.Normal)};
    const MaterialParameters material = ReadMaterialParameters(SurfaceDraw.Properties);
    const SurfaceOutput surface = LIBE_SURFACE_ENTRY(surfaceInput, material);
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
    return PackSurface(surface.WorldNormal, surface.BaseColor, input.Position.z, reflectance, selected);
#endif
}
