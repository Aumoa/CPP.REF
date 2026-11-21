#include <metal_stdlib>
using namespace metal;

struct DrawConstants
{
    float4 Bounds;
    float4 Color;
    float4 UvBounds;
};

struct VertexOutput
{
    float4 Position [[position]];
    float4 Color;
    float2 Uv;
};

vertex VertexOutput VertexMain(uint vertexId [[vertex_id]], constant DrawConstants& draw [[buffer(1)]])
{
    const uint corners[6] =
    {
        0, 1, 2, 2, 1, 3,
    };
    const uint corner = corners[vertexId];
    return
    {
        float4((corner & 1) != 0 ? draw.Bounds.z : draw.Bounds.x,
            (corner & 2) != 0 ? draw.Bounds.w : draw.Bounds.y, 0.0, 1.0),
        draw.Color,
        float2((corner & 1) != 0 ? draw.UvBounds.z : draw.UvBounds.x,
            (corner & 2) != 0 ? draw.UvBounds.w : draw.UvBounds.y),
    };
}

// Numeric texels contain curves/ranges, never rasterized coverage or sRGB color.
float4 LoadData(uint index, uint width, texture2d<float, access::read> curves)
{
    return curves.read(uint2(index % width, index / width));
}

float CrossingX(float2 start, float2 control, float2 end, float y)
{
    const float a = start.y - 2 * control.y + end.y;
    const float b = 2 * (control.y - start.y);
    const float c = start.y - y;
    float t;
    if (abs(a) < 0.0000001)
    {
        t = (y - start.y) / (end.y - start.y);
    }
    else
    {
        const float root = sqrt(max(0.0f, b * b - 4 * a * c));
        const float q = -0.5 * (b + (b >= 0 ? root : -root));
        t = q / a;
        if (t < 0 || t > 1)
        {
            t = c / q;
        }
    }
    t = saturate(t);
    return mix(mix(start.x, control.x, t), mix(control.x, end.x, t), t);
}

float ScanlineCoverage(float y, float left, float right, float4 header, uint width,
    texture2d<float, access::read> curves)
{
    if (y < header.x || y >= header.x + header.y)
    {
        return 0;
    }
    const uint band = min(uint((y - header.x) / header.y * header.z), uint(header.z) - 1);
    const float4 range = LoadData(1 + band, width, curves);
    float cursor = left;
    float covered = 0;
    // Re-scan ordered crossings, preserving thin/disjoint intervals and both fill rules.
    for (uint interval = 0; interval <= uint(range.y) && cursor < right; ++interval)
    {
        float next = right;
        int winding = 0;
        for (uint curve = 0; curve < uint(range.y); ++curve)
        {
            const float4 first = LoadData(uint(range.x) + curve * 2, width, curves);
            const float2 end = LoadData(uint(range.x) + curve * 2 + 1, width, curves).xy;
            const float2 start = first.xy;
            if (y >= min(start.y, end.y) && y < max(start.y, end.y))
            {
                const float x = CrossingX(start, first.zw, end, y);
                if (x > cursor)
                {
                    winding += end.y > start.y ? 1 : -1;
                    next = min(next, x);
                }
            }
        }
        const bool inside = header.w != 0 ? (abs(winding) % 2) != 0 : winding != 0;
        if (inside)
        {
            covered += next - cursor;
        }
        cursor = next;
    }
    return saturate(covered / (right - left));
}

fragment float4 PixelMain(VertexOutput input [[stage_in]], texture2d<float, access::read> curves [[texture(0)]])
{
    const uint width = curves.get_width();
    const float4 header = LoadData(0, width, curves);
    const float2 pixelSize = float2(abs(dfdx(input.Uv.x)), abs(dfdy(input.Uv.y)));
    float coverage = 0;
    for (uint sampleY = 0; sampleY < 16; ++sampleY)
    {
        const float y = input.Uv.y + ((sampleY + 0.5) / 16 - 0.5) * pixelSize.y;
        coverage += ScanlineCoverage(y, input.Uv.x - 0.5 * pixelSize.x,
            input.Uv.x + 0.5 * pixelSize.x, header, width, curves) / 16;
    }
    return float4(input.Color.rgb, input.Color.a * coverage);
}
