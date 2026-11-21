struct DrawConstants
{
    float4 Bounds;
    float4 Color;
    float4 UvBounds;
};

#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<DrawConstants> Draw;
#else
ConstantBuffer<DrawConstants> Draw : register(b0);
#endif

struct VertexOutput
{
    float4 Position : SV_Position;
    float4 Color : COLOR0;
    float2 Uv : TEXCOORD0;
};

VertexOutput VertexMain(uint vertexId : SV_VertexID)
{
    const uint corners[6] =
    {
        0, 1, 2, 2, 1, 3,
    };
    uint corner = corners[vertexId];
    VertexOutput output;
    output.Position = float4((corner & 1) != 0 ? Draw.Bounds.z : Draw.Bounds.x,
        (corner & 2) != 0 ? Draw.Bounds.w : Draw.Bounds.y, 0.0, 1.0);
    output.Color = Draw.Color;
    output.Uv = float2((corner & 1) != 0 ? Draw.UvBounds.z : Draw.UvBounds.x,
        (corner & 2) != 0 ? Draw.UvBounds.w : Draw.UvBounds.y);
    return output;
}

// The texture stores curve coordinates and band ranges, never glyph coverage or SDF pixels.
#ifdef __spirv__
[[vk::binding(0, 0)]] Texture2D<float4> CurveData;
#else
Texture2D<float4> CurveData : register(t0);
#endif

float4 LoadData(uint index, uint width)
{
    return CurveData.Load(int3(index % width, index / width, 0));
}

float CrossingX(float2 start, float2 control, float2 end, float y)
{
    float a = start.y - 2 * control.y + end.y;
    float b = 2 * (control.y - start.y);
    float c = start.y - y;
    float t;
    if (abs(a) < 0.0000001)
    {
        t = (y - start.y) / (end.y - start.y);
    }
    else
    {
        float root = sqrt(max(0, b * b - 4 * a * c));
        float q = -0.5 * (b + (b >= 0 ? root : -root));
        t = q / a;
        if (t < 0 || t > 1)
        {
            t = c / q;
        }
    }
    t = saturate(t);
    return lerp(lerp(start.x, control.x, t), lerp(control.x, end.x, t), t);
}

// Integrate filled horizontal intervals exactly. Unlike point samples, a stroke narrower
// than 1/4 pixel retains its area. Re-scan the band to avoid a fixed crossing-array limit.
float ScanlineCoverage(float y, float left, float right, float4 header, uint width)
{
    if (y < header.x || y >= header.x + header.y)
    {
        return 0;
    }
    uint band = min((uint)((y - header.x) / header.y * header.z), (uint)header.z - 1);
    float4 range = LoadData(1 + band, width);
    float cursor = left;
    float covered = 0;
    [loop]
    for (uint interval = 0; interval <= (uint)range.y && cursor < right; ++interval)
    {
        float next = right;
        int winding = 0;
        [loop]
        for (uint curve = 0; curve < (uint)range.y; ++curve)
        {
            float4 first = LoadData((uint)range.x + curve * 2, width);
            float2 end = LoadData((uint)range.x + curve * 2 + 1, width).xy;
            float2 start = first.xy;
            if (y >= min(start.y, end.y) && y < max(start.y, end.y))
            {
                float x = CrossingX(start, first.zw, end, y);
                if (x > cursor)
                {
                    winding += end.y > start.y ? 1 : -1;
                    next = min(next, x);
                }
            }
        }
        bool inside = header.w != 0 ? (abs(winding) % 2) != 0 : winding != 0;
        if (inside)
        {
            covered += next - cursor;
        }
        cursor = next;
    }
    return saturate(covered / (right - left));
}

float4 PixelMain(VertexOutput input) : SV_Target0
{
    uint width, height;
    CurveData.GetDimensions(width, height);
    // top, height, number of horizontal bands, even-odd flag.
    float4 header = LoadData(0, width);
    float2 pixelSize = float2(abs(ddx(input.Uv.x)), abs(ddy(input.Uv.y)));
    float coverage = 0;
    // Only Y is sampled. X uses exact interval lengths, including holes/overlaps.
    [loop]
    for (uint sampleY = 0; sampleY < 16; ++sampleY)
    {
        float y = input.Uv.y + ((sampleY + 0.5) / 16 - 0.5) * pixelSize.y;
        coverage += ScanlineCoverage(y, input.Uv.x - 0.5 * pixelSize.x,
            input.Uv.x + 0.5 * pixelSize.x, header, width) / 16;
    }
    // Coverage and opacity remain linear; the sRGB target handles RGB encoding after blending.
    return float4(input.Color.rgb, input.Color.a * coverage);
}
