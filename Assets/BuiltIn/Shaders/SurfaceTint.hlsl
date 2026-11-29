SurfaceOutput EvaluateSurface(SurfaceInput input, MaterialParameters material)
{
    const SurfaceOutput surface =
    {
        material.Tint.rgb,
        input.WorldNormal,
    };
    return surface;
}
