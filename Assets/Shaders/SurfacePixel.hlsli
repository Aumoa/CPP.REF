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
    const SurfaceInput surfaceInput = {input.Normal};
    const MaterialParameters material = ReadMaterialParameters(SurfaceDraw.Properties);
    const SurfaceOutput surface = LIBE_SURFACE_ENTRY(surfaceInput, material);
#if LIBE_SURFACE_UNLIT
    return PackUnlitSurface(surface.BaseColor, input.Position.z);
#else
    return PackSurface(surface.WorldNormal, surface.BaseColor, input.Position.z);
#endif
}
