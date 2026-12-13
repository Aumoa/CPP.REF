#pragma once
#include "ShaderPlatform.hlsli"

#if defined(LIBE_SURFACE_DEFORMATION)
LIBE_BINDING(4, 0)
#elif LIBE_SHADER_RAY_DISPATCH
LIBE_BINDING(6, 0)
#else
LIBE_BINDING(1, 1)
#endif
StructuredBuffer<float4> SurfaceMaterialRows : register(t9);
