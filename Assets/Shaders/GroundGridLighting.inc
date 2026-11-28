float GridLine(float distanceToLine, float footprint, float halfWidth)
{
    const float pixels = distanceToLine / max(footprint, 0.0001);
    return 1.0 - smoothstep(halfWidth, halfWidth + 1.0, pixels);
}

float GridLines(float2 coordinates, float2 footprint)
{
    const float2 distanceToLine = abs(LIBE_GRID_FRACT(coordinates + 0.5) - 0.5);
    const float x = GridLine(distanceToLine.x, footprint.x, 0.0);
    const float z = GridLine(distanceToLine.y, footprint.y, 0.0);
    return max(x, z) * (1.0 - smoothstep(0.20, 0.55, max(footprint.x, footprint.y)));
}

float4 ShadeGroundGrid(float3 ray, float3 eye)
{
    const float rayY = max(abs(ray.y), 0.0001) * (ray.y < 0.0 ? -1.0 : 1.0);
    const float distanceAlongRay = -eye.y / rayY;
    const float2 coordinates = eye.xz + distanceAlongRay * ray.xz;
    const float2 footprint = fwidth(coordinates);
    const float minor = GridLines(coordinates, footprint);
    const float major = GridLines(coordinates * 0.1, footprint * 0.1);
    const float redAxis = GridLine(abs(coordinates.y), footprint.y, 0.65);
    const float blueAxis = GridLine(abs(coordinates.x), footprint.x, 0.65);
    const float originDistance = length(coordinates);
    const float origin = 1.0 - smoothstep(0.14, 0.14 + max(fwidth(originDistance), 0.001), originDistance);

    float3 color = float3(0.64, 0.67, 0.71);
    color = LIBE_GRID_MIX(color, float3(0.98, 0.055, 0.04), redAxis);
    color = LIBE_GRID_MIX(color, float3(0.028, 0.24, 0.98), blueAxis);
    color = LIBE_GRID_MIX(color, float3(1.0, 0.66, 0.055), origin);

    const float distanceFromEye = abs(distanceAlongRay) * length(ray);
    const float fade = (1.0 - smoothstep(35.0, 150.0, distanceFromEye)) * step(0.001, distanceAlongRay);
    const float alpha = max(max(0.28 * minor, 0.47 * major), max(max(redAxis, blueAxis) * 0.90, origin));
    return float4(color, alpha * fade);
}
