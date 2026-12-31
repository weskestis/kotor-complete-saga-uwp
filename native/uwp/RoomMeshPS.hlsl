#include "RoomFrame.hlsli"

Texture2DArray<float4> colorTexture : register(t0);
Texture2DArray<float4> bakedTexture : register(t1);
TextureCube<float4> environment : register(t2);
SamplerState repeatSampler : register(s0);
SamplerState clampSampler : register(s1);

float3 localLight(float3 world, float3 n, float4 source, float4 color)
{
    float3 delta = source.xyz - world;
    float d2 = dot(delta, delta);
    float falloff = saturate(1 - d2 * source.w);
    float incidence = saturate(dot(n, delta) * rsqrt(max(d2, .0001)));
    return color.rgb * color.w * falloff * falloff * (.14 + .5 * incidence);
}

float4 main(float4 pixel : SV_Position, float3 world : TEXCOORD0,
            float3 normal : TEXCOORD1, float4 uv : TEXCOORD2,
            float4 spriteColor : TEXCOORD3) : SV_Target
{
    [branch] if (surfaceMode.y > 0)
    {
        float4 sprite = colorTexture.SampleLevel(clampSampler, float3(uv.xy, 0), 0);
        return sprite * spriteColor;
    }
    float3 viewer = eye.xyz - world;
    float3 n = cross(ddx(world), ddy(world));
    n *= rsqrt(max(dot(n, n), 1.0e-20));
    if (dot(n, viewer) < 0) n = -n;
    // Keep an inspection path for earlier compact geometry-only imports.
    [branch] if (tint.w < 0) return float4(n, dot(world - eye.xyz, forward.xyz));

    float3 uvw = float3(uv.xy, rotation.y);
    float4 base = 1;
    if (features.x > 0)
    {
        if (features.w > 0) base = colorTexture.Sample(clampSampler, uvw);
        else base = colorTexture.Sample(repeatSampler, uvw);
    }
    if (dot(normal, normal) > .0001) n = normalize(normal);
    if (dot(n, viewer) < 0) n = -n;
    float3 light = 1;
    if (features.y > 0)
    {
        // The original BIF lightmaps are modulated in display color space.
        light = bakedTexture.Sample(clampSampler, float3(uv.zw, 0)).rgb * 2;
    }
    else if (rotation.z > 0)
    {
        // Movable meshes do not include baked lightmap coordinates.
        float3 viewDir = viewer * rsqrt(max(dot(viewer,viewer), .001));
        float key = saturate(dot(n, normalize(float3(-.35,-.24,.75) + .35*viewDir)));
        light = float3(.54,.57,.60) + key * float3(.66,.65,.60) + .18*saturate(dot(viewDir,n));
        float3 local = localLight(world,n,lights[0],lights[1]) + localLight(world,n,lights[2],lights[3]);
        light = light * (1 - .3*saturate(max(local.r,max(local.g,local.b)))) + local;
    }
    float3 result = base.rgb * tint.rgb * light;
    if (features.z > 0)
    {
        // On reflective surfaces alpha is the inverse reflection weight.
        float3 direction = reflect(-viewer, n);
        result += environment.Sample(clampSampler, direction).rgb * (1 - base.a);
        base.a = 1;
    }
    if (tint.w > 2.5) clip(base.a - .5);
    if (tint.w < .5 && features.x > 0 && features.z == 0) clip(base.a - .001);
    float opacity = tint.w > .5 && tint.w < 2.5 ? base.a : 1.0;
    return float4(result, opacity * surfaceMode.x);
}
