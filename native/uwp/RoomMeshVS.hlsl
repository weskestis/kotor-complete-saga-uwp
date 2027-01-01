#include "RoomFrame.hlsli"
Buffer<float4> palette : register(t0);

struct Output
{
    float4 screen : SV_Position;
    float3 world : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float4 uv : TEXCOORD2;
    float4 spriteColor : TEXCOORD3;
};

float3 localToWorld(float3 p)
{
    p.xz = p.xz * tilt.z + float2(-p.z, p.x) * tilt.w;
    p.yz = p.yz * tilt.x + float2(-p.z, p.y) * tilt.y;
    float2 rotated = p.xy * rotation.x + float2(p.y, -p.x) * translation.w;
    return float3(rotated, p.z);
}

Output main(float3 position : POSITION, float3 normal : NORMAL, float4 uv : TEXCOORD,
            uint4 joints : BLENDINDICES, float4 weights : BLENDWEIGHT)
{
    Output output;
    [branch] if (rotation.w > 0)
    {
        float4 r0 = 0, r1 = 0, r2 = 0;
        [unroll] for (uint i = 0; i < 4; i++)
        {
            uint at = (uint(rotation.w) - 1u + joints[i]) * 3;
            r0 += weights[i] * palette[at];
            r1 += weights[i] * palette[at+1];
            r2 += weights[i] * palette[at+2];
        }
        float4 p = float4(position, 1);
        position = float3(dot(r0,p), dot(r1,p), dot(r2,p));
        normal = float3(dot(r0.xyz,normal), dot(r1.xyz,normal), dot(r2.xyz,normal));
    }
    output.world = tint.w < 0 ? position : localToWorld(position) + translation.xyz;
    output.normal = localToWorld(normal);
    output.uv = uv + offsetUV;
    output.spriteColor = weights;
    output.screen = shadowSource.w > 0 ? float4(shadowClip(output.world),1) :
                    mul(float4(output.world, 1), viewProjection);
    if (surfaceMode.w > 0)
    {
        float aspectScale = .75 * up.w / right.w;
        output.screen.xy *= max(float2(1,1),float2(aspectScale,1 / aspectScale));
    }
    return output;
}
