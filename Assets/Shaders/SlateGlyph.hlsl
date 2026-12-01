#include "ShaderPlatform.hlsli"

struct DrawConstants
{
    float4 Bounds;
    float4 Color;
    float4 UvBounds;
    float4 Data;
};

LIBE_PUSH_CONSTANT(DrawConstants, Draw, 0);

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
LIBE_BINDING(0, 0) Texture2D<float4> CurveData : register(t0);

float4 LoadData(uint index, uint width)
{
    index += uint(Draw.Data.x);
    return CurveData.Load(int3(index % width, index / width, 0));
}

// CPU-prepared texels: X polynomial a,b,c and normalized Y control k;
// followed by minY,maxY,1/(maxY-minY),original winding direction.
float CrossingX(float4 polynomial, float4 range, float y)
{
    float u = saturate((y - range.x) * range.z);
    float k = polynomial.w;
    // u = 2*k*t + (1-2*k)*t*t. Rationalizing the positive root also
    // covers straight lines (k=0.5), with no quadratic/linear or root-selection branch.
    float denominator = k + sqrt(max(0.0, k * k + (1.0 - 2.0 * k) * u));
    // k=u=0 is the stationary start endpoint: its correct parameter is t=0.
    float t = saturate(u / max(denominator, 1.0e-20));
    return (polynomial.x * t + polynomial.y) * t + polynomial.z;
}

// Integrate filled horizontal intervals exactly. Unlike point samples, a stroke narrower
// than 1/4 pixel retains its area. Re-scan the band to avoid a fixed crossing-array limit.
float GeneralScanlineCoverage(float y, float left, float right, float4 header, uint width)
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
            float4 polynomial = LoadData((uint)range.x + curve * 2, width);
            float4 curveRange = LoadData((uint)range.x + curve * 2 + 1, width);
            if (y >= curveRange.x && y < curveRange.y)
            {
                float x = CrossingX(polynomial, curveRange, y);
                if (x > cursor)
                {
                    winding += (int)curveRange.w;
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

// Band records are sorted on the CPU at the band midpoint. Validate that order
// at the actual sample before accepting a single linear winding/area sweep.
// Order changes and nonclosed input retain the general path; both paths handle overlaps.
float ScanlineCoverage(float y, float left, float right, float4 header, uint width)
{
    if (y < header.x || y >= header.x + header.y)
    {
        return 0.0;
    }
    uint band = min(uint((y - header.x) / header.y * header.z), uint(header.z) - 1);
    float4 range = LoadData(1 + band, width);
    float previous = -3.402823466e+38;
    float cursor = left;
    float covered = 0.0;
    int winding = 0;
    [loop]
    for (uint curve = 0; curve < uint(range.y); ++curve)
    {
        float4 curveRange = LoadData(uint(range.x) + curve * 2 + 1, width);
        if (y >= curveRange.x && y < curveRange.y)
        {
            float4 polynomial = LoadData(uint(range.x) + curve * 2, width);
            float x = CrossingX(polynomial, curveRange, y);
            if (x < previous)
            {
                return GeneralScanlineCoverage(y, left, right, header, width);
            }
            previous = x;
            float next = clamp(x, left, right);
            bool inside = header.w != 0.0 ? (winding & 1) != 0 : winding != 0;
            covered += inside ? next - cursor : 0.0;
            winding += int(curveRange.w);
            cursor = next;
        }
    }
    if (winding != 0)
    {
        return GeneralScanlineCoverage(y, left, right, header, width);
    }
    return saturate(covered / (right - left));
}

float EvaluateCoverage(float2 uv)
{
    uint width, height;
    CurveData.GetDimensions(width, height);
    // top, height, number of horizontal bands, even-odd flag.
    float4 header = LoadData(0, width);
    float2 pixelSize = float2(abs(ddx(uv.x)), abs(ddy(uv.y)));
    if (uv.y + 0.5 * pixelSize.y <= header.x ||
        uv.y - 0.5 * pixelSize.y >= header.x + header.y)
    {
        discard;
    }
    float coverage = 0;
    // Only Y is sampled. X uses exact interval lengths, including holes/overlaps.
    [loop]
    for (uint sampleY = 0; sampleY < 16; ++sampleY)
    {
        float y = uv.y + ((sampleY + 0.5) / 16 - 0.5) * pixelSize.y;
        coverage += ScanlineCoverage(y, uv.x - 0.5 * pixelSize.x,
            uv.x + 0.5 * pixelSize.x, header, width) / 16;
    }
    return coverage;
}

float4 PixelMain(VertexOutput input) : SV_Target0
{
    // Coverage and opacity remain linear; the sRGB target handles RGB encoding after blending.
    return float4(input.Color.rgb, input.Color.a * EvaluateCoverage(input.Uv));
}

float CoverageMain(VertexOutput input) : SV_Target0
{
    return EvaluateCoverage(input.Uv);
}
