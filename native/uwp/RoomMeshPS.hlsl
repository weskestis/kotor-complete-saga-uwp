#include "RoomFrame.hlsli"

Texture2DArray<float4> colorTexture : register(t0);
Texture2DArray<float4> bakedTexture : register(t1);
TextureCube<float4> environment : register(t2);
Texture2DArray<float4> normalTexture : register(t3);
Texture2D<float> shadowMap : register(t4);
Texture2DArray<float4> fieldTexture : register(t5);
SamplerState repeatSampler : register(s0);
SamplerState clampSampler : register(s1);
SamplerComparisonState shadowSampler : register(s2);

float characterShadow(float3 world)
{
    float3 projected = shadowClip(world);
    float edge = max(abs(projected.x),abs(projected.y));
    if (edge > 1 || projected.z < 0 || projected.z > 1) return 1;
    float2 uv = projected.xy * float2(.5,-.5) + .5;
    // Each depth unit represents 32 metres in shadowClip. Find the closest
    // caster across this texel footprint. Uncovered floor and distant decks
    // need no comparison taps. Keep the contact bias under a centimetre.
    float4 block = shadowMap.GatherRed(clampSampler,uv);
    float nearest = min(min(block.x,block.y),min(block.z,block.w));
    float separation = 32 * (projected.z - nearest);
    [branch] if (separation <= .006 || separation >= 7) return 1;
    float depth = projected.z - .006 / 32;
    // Retain crisp foot contact, softening silhouettes above the floor.
    float2 d = lerp(.00018,.00087,saturate(separation*.65));
    float lit = shadowMap.SampleCmpLevelZero(shadowSampler,uv-d,depth);
    lit += shadowMap.SampleCmpLevelZero(shadowSampler,uv+d,depth);
    lit += shadowMap.SampleCmpLevelZero(shadowSampler,uv+float2(d.x,-d.y),depth);
    lit += shadowMap.SampleCmpLevelZero(shadowSampler,uv+float2(-d.x,d.y),depth);
    float floorWeight = 1 - smoothstep(3.5,7.0,separation);
    return 1 - (1 - .25 * lit) * shadowSource.z * saturate((1-edge)*6) * floorWeight;
}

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
            float4 spriteColor : TEXCOORD3, bool clockwise : SV_IsFrontFace) : SV_Target
{
    float3 viewer = eye.xyz - world;
    // Keep an inspection path for earlier compact geometry-only imports.
    [branch] if (tint.w < 0) {
        float3 face = cross(ddx(world), ddy(world));
        face *= rsqrt(max(dot(face,face),1.0e-20));
        if (dot(face,viewer) < 0) face = -face;
        return float4(face, dot(world - eye.xyz, forward.xyz));
    }
    // The room triangles face out counterclockwise. Our two-sided raster
    // state reports clockwise triangles as front faces. For inset cameras
    // reject only the reverse side of nearby opaque room surfaces.
    if (display.w > 0 && clockwise && rotation.z == 0 && tint.w == 0)
        clip(dot(world - eye.xyz, forward.xyz) - display.w);

    float3 uvw = float3(uv.xy, rotation.y);
    float4 base = 1;
    if (features.x > 0)
    {
        if (features.w > 0) base = colorTexture.Sample(clampSampler, uvw);
        else base = colorTexture.Sample(repeatSampler, uvw);
    }
    // The depth-only pass binds this shader only for masked materials.
    // Test the same texture slice and animated UVs as the main pass.
    [branch] if (shadowSource.w > 0) {
        clip(base.a - .5);
        return 0;
    }
    [branch] if (surfaceMode.y > 0) return base * spriteColor;
    // Static lightmapped walls often need no normal at all. Test only
    // uniform material/frame flags so the derivatives stay quad coherent.
    float3 n = 0;
    bool needsNormal = rotation.z > 0 || shadowSource.z > 0 || weaponLights[1].w > 0 ||
                       field.w >= 0 || features.z > 0;
    [branch] if (needsNormal)
    {
        n = cross(ddx(world),ddy(world));
        n *= rsqrt(max(dot(n,n),1.0e-20));
        if (dot(normal,normal) > .0001) n = normalize(normal);
        if (dot(n,viewer) < 0) n = -n;
    }
    if (needsNormal && bump.w > 0)
    {
        float3 dpdx = ddx(world), dpdy = ddy(world);
        float2 dx = ddx(uv.xy), dy = ddy(uv.xy);
        float3 tangent = dpdx * dy.y - dpdy * dx.y;
        float3 bitangent = dpdy * dx.x - dpdx * dy.x;
        float signUV = dx.x * dy.y < dy.x * dx.y ? -1 : 1;
        tangent *= signUV * rsqrt(max(dot(tangent,tangent),1.e-22));
        bitangent *= signUV * rsqrt(max(dot(bitangent,bitangent),1.e-22));
        float3 detail = normalTexture.Sample(repeatSampler,float3(uv.xy,bump.y)).xyz * 2 - 1;
        n = normalize(n * max(.1,detail.z) + bump.z * (tangent*detail.x + bitangent*detail.y));
    }
    float3 light = 1;
    if (features.y > 0)
    {
        // The original BIF lightmaps are modulated in display color space.
        light = bakedTexture.Sample(clampSampler, float3(uv.zw, 0)).rgb * 2;
        // Bright daylight can overrun the SDR target in all three channels,
        // erasing the ripples on sand and the pattern on polished floors.
        // Compress just the high end with one multiplier to retain hue.
        // Keep the full shadow range and let emissive effects add normally.
        float3 peak = light * (.35 + .65 * base.rgb * tint.rgb);
        light /= 1 + .66 * max(0, max(peak.r, max(peak.g, peak.b)) - .72);
    }
    else if (rotation.z > 0 && emission.w < .5)
    {
        // Movable meshes do not include baked lightmap coordinates.
        float3 viewDir = viewer * rsqrt(max(dot(viewer,viewer), .001));
        float3 overhead = shadowSource.z > 0 ? float3(shadowSource.xy,1) : float3(-.42,-.25,1);
        float key = saturate(dot(n, normalize(overhead + .38*viewDir)));
        float3 ambient = lerp(float3(.45,.44,.42),float3(.63,.70,.78),.5+.5*n.z);
        light = ambient * atmosphere.xyz + key * float3(.66,.65,.60) + .18*saturate(dot(viewDir,n));
        float3 local = localLight(world,n,lights[0],lights[1]) + localLight(world,n,lights[2],lights[3]);
        light = light * (1 - .3*saturate(max(local.r,max(local.g,local.b)))) + local;
        // Keep cloth and face textures readable in overlapping key lights.
        // Apply one shoulder to RGB, before emissive equipment and weapons.
        float3 diffuse = base.rgb * tint.rgb * light;
        float peak = max(diffuse.r,max(diffuse.g,diffuse.b));
        float excess = max(0, peak - .82);
        light *= 1 - (excess * excess) / ((.18 + excess) * max(.82,peak));
    }
    [branch] if (shadowSource.z > 0 && rotation.z == 0 && n.z > .15)
        light *= characterShadow(world);
    [branch] if (weaponLights[1].w > 0 && emission.w < .5)
    {
        light += localLight(world,n,weaponLights[0],weaponLights[1]);
        light += localLight(world,n,weaponLights[2],weaponLights[3]);
    }
    // A zero self-illumination controller leaves the normal light response
    // intact. This is common on status indicators and animated traffic.
    float3 result = base.rgb * tint.rgb * max(light,emission.xyz);
    [branch] if (field.w >= 0)
    {
        float2 energyUV = uv.xy * fieldUV.xy + fieldUV.zw;
        float3 pattern = fieldTexture.Sample(repeatSampler, float3(energyUV,field.w)).rgb;
        float rim = 1 - saturate(abs(dot(n,viewer)) * rsqrt(max(.0001,dot(viewer,viewer))));
        result += field.rgb * (.065 + .54 * rim * rim + .58 * pattern);
    }
    if (features.z > 0)
    {
        // On reflective surfaces alpha is the inverse reflection weight.
        float3 direction = reflect(-viewer, n);
        float3 reflection = environment.Sample(clampSampler, direction).rgb;
        if (bump.x >= 0)
        {
            float facing = saturate(dot(n,viewer) * rsqrt(max(dot(viewer,viewer),.001)));
            result = lerp(result,reflection,.26 + .56 * pow(1 - facing, 3));
        }
        else result += reflection * (1 - base.a);
        base.a = 1;
    }
    if (surfaceMode.z > 0)
    {
        float haze = saturate((length(viewer) - fogData.w) * atmosphere.w);
        result = lerp(result,tint.w == 2 ? float3(0,0,0) : fogData.xyz,haze);
    }
    if (bump.x >= 0) return float4(result, bump.x * surfaceMode.x);
    if (tint.w > 2.5) clip(base.a - .5);
    // A value of 2 identifies a solid character skin with a material mask.
    if (tint.w < .5 && features.x == 1 && features.z == 0) clip(base.a - .001);
    float opacity = tint.w > .5 && tint.w < 2.5 ? base.a : 1.0;
    return float4(result, opacity * surfaceMode.x);
}
