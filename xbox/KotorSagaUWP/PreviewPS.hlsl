// SPDX-License-Identifier: GPL-3.0-or-later
Texture2D surfaceMap : register(t0);
SamplerState surfaceSampler : register(s0);

float4 main(float4 position : SV_POSITION, float2 uv : TEXCOORD0, float light : TEXCOORD1) : SV_TARGET {
    // Treat alpha as material data so it cannot hide the RGB preview.
    return float4(surfaceMap.Sample(surfaceSampler, uv).rgb * light, 1.0);
}
