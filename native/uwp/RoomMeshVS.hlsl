#include "RoomFrame.hlsli"

float4 main(float3 world : POSITION, out float3 position : TEXCOORD0) : SV_Position
{
    position = world;
    return mul(float4(world, 1), viewProjection);
}
