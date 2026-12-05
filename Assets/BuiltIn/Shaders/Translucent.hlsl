float4 EvaluateTransparency(SurfaceInput input, MaterialParameters material)
{
    return float4(material.Tint.rgb, material.Tint.a * material.Opacity);
}
