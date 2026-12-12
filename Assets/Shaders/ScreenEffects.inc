// Raster effect implementations consume the same G-buffer and output slots as ray effects.
#if !LIBE_SHADER_RAY_DISPATCH && !LIBE_SHADER_RAY_COMPUTE
LIBE_BINDING(0, 0) Texture2D<float> ShadowDepth : register(t6);

float4 ShadowMapVertex(float3 position : POSITION) : SV_Position
{
    return TransformPosition(float4(position, 1.0), Pass.Rows);
}

float2 ShadowMapPixel(LightingVertexOutput input) : SV_Target0
{
    const int2 pixel = int2(input.Position.xy);
    const float4 surface = Geometry.Load(int3(pixel, 0));
    if (surface.w < 0.0 || IsUnlitSurface(surface))
    {
        discard;
    }
    // This pass receives camera clip -> light clip, not clip -> world.
    const float4 shadow = TransformPosition(float4(input.ClipXY, surface.w, 1.0), Pass.Rows);
    const float3 ndc = shadow.xyz / shadow.w;
    const float2 uv = ndc.xy * float2(0.5, -0.5) + 0.5;
    if (any(uv < 0.0) || any(uv > 1.0) || ndc.z < 0.0 || ndc.z > 1.0)
    {
        return 1.0;
    }
    uint width;
    uint height;
    ShadowDepth.GetDimensions(width, height);
    const int2 size = int2(width, height);
    const int2 center = int2(uv * float2(size));
    const float slope = 1.0 - saturate(dot(UnpackNormal(surface.xy), Pass.RotationOrLight.xyz));
    const float depth = ndc.z - (0.0003 + slope * 0.001);
    float visible = 0.0;
    for (int y = -1; y <= 1; ++y)
    {
        for (int x = -1; x <= 1; ++x)
        {
            visible += depth <= ShadowDepth.Load(int3(clamp(center + int2(x, y), 0, size - 1), 0)) ? 1.0 : 0.0;
        }
    }
    return (visible / 9.0).xx;
}

float2 PixelToClip(float2 pixel)
{
    return (pixel + 0.5 - Pass.Viewport.xy) / Pass.Viewport.zw * float2(2.0, -2.0) + float2(-1.0, 1.0);
}

float3 SurfacePosition(int2 pixel, float depth)
{
    const float4 world = TransformPosition(float4(PixelToClip(pixel), depth, 1.0), Pass.Rows);
    return world.xyz / world.w;
}

float2 ProjectWorld(float3 position)
{
    const float3 delta = position - Pass.CameraPosition.xyz;
    const float3 right = Pass.Rows[0].xyz;
    const float3 up = Pass.Rows[1].xyz;
    const float viewDepth = dot(delta, ReflectionViewForward());
    const float2 ndc = float2(dot(delta, right) / dot(right, right), dot(delta, up) / dot(up, up)) /
        (IsPerspectiveView() ? max(viewDepth, 1e-5) : 1.0);
    return Pass.Viewport.xy + Pass.Viewport.zw * (ndc * float2(0.5, -0.5) + 0.5);
}

bool InView(int2 pixel)
{
    return all(pixel >= int2(Pass.Viewport.xy)) && all(pixel < int2(Pass.Viewport.xy + Pass.Viewport.zw));
}

float2 SsaoPixel(LightingVertexOutput input) : SV_Target0
{
    const int2 pixel = int2(input.Position.xy);
    const float4 surface = Geometry.Load(int3(pixel, 0));
    if (surface.w < 0.0 || IsUnlitSurface(surface))
    {
        discard;
    }
    const float3 position = SurfacePosition(pixel, surface.w);
    const float3 normal = UnpackNormal(surface.xy);
    const float radius = 0.75;
    const float pixelRadius = clamp(length(ProjectWorld(position + normalize(Pass.Rows[0].xyz) * radius) -
        (float2(pixel) + 0.5)), 2.0, 96.0);
    // Rotated spiral sampling; geometric range and horizon tests reject unrelated depth layers.
    const float rotation = frac(dot(float2(pixel), float2(0.06711056, 0.00583715))) * 6.2831853;
    float occlusion = 0.0;
    for (uint index = 0; index < 16; ++index)
    {
        const float angle = rotation + float(index) * 2.39996323;
        const float distance = sqrt((float(index) + 0.5) / 16.0) * pixelRadius;
        const int2 tap = pixel + int2(round(float2(cos(angle), sin(angle)) * distance));
        if (!InView(tap))
        {
            continue;
        }
        const float4 neighbor = Geometry.Load(int3(tap, 0));
        if (neighbor.w < 0.0 || IsCameraOnlySurface(neighbor))
        {
            continue;
        }
        const float3 delta = SurfacePosition(tap, neighbor.w) - position;
        const float lengthSquared = dot(delta, delta);
        const float horizon = max(0.0, dot(normal, delta) - 0.015);
        occlusion += saturate(horizon * rsqrt(max(lengthSquared, 1e-6)) * 2.0) *
            saturate(1.0 - lengthSquared / (radius * radius));
    }
    return saturate(1.0 - occlusion / 16.0).xx;
}

float3 ScreenReflectedRadiance(float3 origin, float3 direction, int2 receiver)
{
    int2 pixel;
    const bool perspective = IsPerspectiveView();
    const float3 forward = ReflectionViewForward();
    const ScreenReflectionView view =
    {
        Pass.Viewport, Pass.Rows[0].xyz, Pass.Rows[1].xyz, forward, uint(perspective),
        perspective ? Pass.Rows[2].w : dot(Pass.Rows[2].xyz, forward),
        perspective ? Pass.Rows[3].w : dot(Pass.Rows[3].xyz - Pass.CameraPosition.xyz, forward),
    };
    const float confidence = TraceScreenReflection(Geometry, view, origin - Pass.CameraPosition.xyz,
        direction, receiver, pixel);
    const float3 sky = ReflectionSky(direction);
    if (confidence <= 0.0)
    {
        return sky;
    }
    const float4 surface = Geometry.Load(int3(pixel, 0));
    const float3 albedo = UnpackAlbedo(surface.z);
    const float3 normal = UnpackNormal(surface.xy);
#if LIBE_WITH_TOON_RENDERING
    if (IsToonFaceSurface(surface))
    {
        const float3 toon = ShadeToonFace(albedo, normal, Pass.RotationOrLight.xyz, Pass.InverseScaleOrRadiance.xyz);
        return lerp(sky, toon, confidence);
    }
    if (IsToonSurface(surface))
    {
        const float3 toon = ShadeToon(albedo, normal, Pass.RotationOrLight.xyz, -direction,
            Pass.InverseScaleOrRadiance.xyz, 1.0, ToonLightingParameters(surface));
        return lerp(sky, toon, confidence);
    }
#endif
    const float diffuse = saturate(dot(normal, Pass.RotationOrLight.xyz));
    const float3 radiance = IsUnlitSurface(surface) ? albedo : albedo *
        (1.0 - UnpackReflectance(surface.xy).y) * (0.25 + diffuse * Pass.InverseScaleOrRadiance.xyz);
    return lerp(sky, radiance, confidence);
}

float4 SsrPixel(LightingVertexOutput input) : SV_Target0
{
    const int2 pixel = int2(input.Position.xy);
    const float4 surface = Geometry.Load(int3(pixel, 0));
    if (surface.w < 0.0 || IsUnlitSurface(surface))
    {
        discard;
    }
    const ReflectionSample sample = PrepareReflection(surface, float4(input.ClipXY, surface.w, 1.0));
    if (!any(sample.Weight > 0.0))
    {
        return 0.0;
    }
    float3 radiance = ReflectionSky(sample.Direction);
    if (sample.Count != 0)
    {
        const ReflectionCone cone = PrepareReflectionCone(sample, uint2(pixel));
        radiance = 0.0;
        for (uint index = 0; index < sample.Count; ++index)
        {
            radiance += ScreenReflectedRadiance(sample.Origin, ReflectionDirection(sample, cone, index), pixel);
        }
        radiance /= float(sample.Count);
    }
    return float4(ComposeReflection(sample, radiance), 0.0);
}
#endif
