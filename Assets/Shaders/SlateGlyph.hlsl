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

float4 PixelMain(VertexOutput input) : SV_Target0
{
    uint width, height;
    CurveData.GetDimensions(width, height);
    // top, height, number of horizontal bands, even-odd flag.
    float4 header = LoadData(0, width);
    float2 pixelSize = float2(abs(ddx(input.Uv.x)), abs(ddy(input.Uv.y)));
    float4 sampleXs = input.Uv.x + float4(-0.375, -0.125, 0.125, 0.375) * pixelSize.x;
    float coverage = 0;
    [unroll]
    for (uint sampleY = 0; sampleY < 4; ++sampleY)
    {
        float y = input.Uv.y + ((sampleY + 0.5) / 4 - 0.5) * pixelSize.y;
        if (y < header.x || y >= header.x + header.y)
        {
            continue;
        }
        uint band = min((uint)((y - header.x) / header.y * header.z), (uint)header.z - 1);
        float4 range = LoadData(1 + band, width);
        float4 winding = 0;
        [loop]
        for (uint curve = 0; curve < (uint)range.y; ++curve)
        {
            float4 first = LoadData((uint)range.x + curve * 2, width);
            float2 end = LoadData((uint)range.x + curve * 2 + 1, width).xy;
            float2 start = first.xy;
            if (y >= min(start.y, end.y) && y < max(start.y, end.y))
            {
                float x = CrossingX(start, first.zw, end, y);
                winding += float4(x > sampleXs) * (end.y > start.y ? 1.0f : -1.0f);
            }
        }
        float4 inside = header.w != 0 ? fmod(abs(winding), 2.0) : saturate(abs(winding));
        coverage += dot(inside, float4(0.0625, 0.0625, 0.0625, 0.0625));
    }
    return float4(input.Color.rgb, input.Color.a * coverage);
}
