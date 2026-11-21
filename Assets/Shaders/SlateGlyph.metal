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

// Shared CPU data: X polynomial a,b,c, normalized Y control k; Y range/inverse/direction.
float CrossingX(float4 polynomial, float4 range, float y)
{
    const float u = saturate((y - range.x) * range.z);
    const float k = polynomial.w;
    const float denominator = k + sqrt(max(0.0f, k * k + (1.0f - 2.0f * k) * u));
    // The stationary start endpoint k=u=0 has t=0.
    const float t = saturate(u / max(denominator, 1.0e-20f));
    return (polynomial.x * t + polynomial.y) * t + polynomial.z;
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
            const float4 polynomial = LoadData(uint(range.x) + curve * 2, width, curves);
            const float4 curveRange = LoadData(uint(range.x) + curve * 2 + 1, width, curves);
            if (y >= curveRange.x && y < curveRange.y)
            {
                const float x = CrossingX(polynomial, curveRange, y);
                if (x > cursor)
                {
                    winding += int(curveRange.w);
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
