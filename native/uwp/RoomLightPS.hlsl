#include "RoomFrame.hlsli"
Texture2D<float4> surfaces : register(t0);

// Without the game's material and lightmap pass, use a neutral inspection
// light. All edges and local occlusion come from the actual room geometry.
float4 main(float4 pixel : SV_Position) : SV_Target
{
    int2 here = int2(pixel.xy);
    float4 surface = surfaces.Load(int3(here, 0));
    // Apply a security camera or droid view only to the color buffer.
    // Dialog captions and HUD are composed after this pass.
    [branch] if (filterTint.w >= 0)
    {
        float grey = dot(surface.rgb,float3(.299,.587,.114));
        float3 color = lerp(grey.xxx,surface.rgb,filterTint.w) * filterTint.rgb;
        if (display.x > 0)
        {
            float noise = frac(52.982 * frac(dot(pixel.xy,float2(.06711,.00584)) + floor(display.y * 24) * .032));
            color *= 1 - .12 * (here.y & 1);
            color += .07 * (noise - .5);
        }
        return float4(saturate(color),1);
    }
    if (surface.w == 0) return float4(.018, .048, .078, 1);

    float3 normal = surface.xyz;
    float depth = surface.w;
    float2 invSize = float2(right.w, up.w);
    int2 hi = int2(round(1.0 / invSize)) - 1;
    float2 ndc = (pixel.xy * invSize * 2 - 1) * float2(1, -1);
    float3 ray = forward.xyz + right.xyz * ndc.x + up.xyz * ndc.y;
    float3 delta = ray * depth;
    float distanceToEye = length(delta);
    float3 viewer = -delta / distanceToEye;

    // One-pixel crease accents plus wider, view-depth-scaled contact shadows.
    // Reject distant silhouettes when estimating local occlusion.
    float edge = 0;
    float occlusion = 0;
    int radius = int(clamp(round(.095 / (depth * up.w)), 2.0, 18.0));
    const int2 axis[4] = { int2(-1,0), int2(1,0), int2(0,-1), int2(0,1) };
    [unroll] for (int i = 0; i < 4; ++i)
    {
        int2 adjacent = clamp(here + axis[i], int2(0,0), hi);
        float4 nearSurface = surfaces.Load(int3(adjacent, 0));
        float discontinuity = smoothstep(.015, .10, (nearSurface.w - depth) / depth);
        float crease = smoothstep(.05, .60, 1 - dot(normal, nearSurface.xyz));
        edge = max(edge, max(discontinuity, .45 * crease));

        int2 at = clamp(here + radius * axis[i], int2(0,0), hi);
        float z = surfaces.Load(int3(at, 0)).w;
        float2 stepNdc = float2(at - here) * invSize * float2(2, -2);
        float3 offset = ray * (z - depth) + z * (right.xyz * stepNdc.x + up.xyz * stepNdc.y);
        float d2 = dot(offset, offset);
        float weight = saturate(1 - d2 * 2.2) * saturate(z * 20);
        occlusion += saturate(dot(normal, offset) * rsqrt(max(d2, .0001)) - .08) * weight;
    }

    float3 lamp = up.xyz * .60 - right.xyz * .32 - delta;
    float falloff = 1 / (1 + .125 * dot(lamp, lamp));
    float3 light = normalize(lamp);
    float diffuse = saturate(dot(normal, light));
    float gloss = pow(saturate(dot(normal, normalize(light + viewer))), 36);
    float3 sky = float3(.075, .156, .211) * (.70 + .30 * normal.z);
    float key = saturate(dot(normal, float3(-.44, .54, .717)));
    float3 illumination = sky + float3(.19, .255, .28) * key;
    illumination += float3(.45, .70, .82) * (diffuse + .30 * gloss) * falloff;
    illumination *= 1 - min(.60, .34 * occlusion);
    illumination += edge * float3(.062, .16, .193);
    float fog = 1 - exp2(-.0025 * distanceToEye * distanceToEye);
    illumination = lerp(illumination, float3(.009, .024, .048), fog);
    return float4(sqrt(illumination / (1 + illumination)), 1);
}
