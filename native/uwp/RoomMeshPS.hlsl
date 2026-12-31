#include "RoomFrame.hlsli"

// Geometric face normals require only the original PC position and index
// streams. Face the eye for two-sided architecture and mirrored pieces.
float4 main(float4 pixel : SV_Position, float3 position : TEXCOORD0) : SV_Target
{
    float3 n = cross(ddx(position), ddy(position));
    n *= rsqrt(max(dot(n, n), 1.0e-20));
    if (dot(n, eye.xyz - position) < 0) n = -n;
    return float4(n, 1.0 / pixel.w);
}
