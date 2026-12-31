#include "RoomFrame.hlsli"

struct Output
{
    float4 screen : SV_Position;
    float3 world : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float4 uv : TEXCOORD2;
};

float3 localToWorld(float3 p)
{
    float2 rotated = p.xy * rotation.x + float2(p.y, -p.x) * translation.w;
    return float3(rotated, p.z);
}

Output main(float3 position : POSITION, float3 normal : NORMAL, float4 uv : TEXCOORD)
{
    Output output;
    output.world = tint.w < 0 ? position : localToWorld(position) + translation.xyz;
    output.normal = localToWorld(normal);
    output.uv = uv;
    output.screen = mul(float4(output.world, 1), viewProjection);
    return output;
}
