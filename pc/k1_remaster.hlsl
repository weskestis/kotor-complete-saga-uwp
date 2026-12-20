// SPDX-License-Identifier: GPL-2.0-or-later
// Full-screen SM5 pass. Input and output use the same bottom-up row order
// and display-encoded RGBA8 UNORM values. Do not bind sRGB texture views.
Texture2D<float4> scene : register(t0);
Texture2D<float> depthMap : register(t1);
SamplerState linearClamp : register(s0);

cbuffer Frame : register(b0)
{
    float2 invSize;
    float hasDepth;
    float amount;
};

float4 VSMain(uint id : SV_VertexID) : SV_Position
{
    float2 corner = float2((id << 1u) & 2u, id & 2u);
    return float4(corner * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
}

float luma(float3 rgb)
{
    return dot(rgb, float3(0.2126, 0.7152, 0.0722));
}

float peak(float3 rgb)
{
    return max(rgb.r, max(rgb.g, rgb.b));
}

float3 colorAt(float2 uv)
{
    return scene.SampleLevel(linearClamp, uv, 0.0).rgb;
}

// Bias toward bright, saturated emitters. Suppress white text and broad
// gray panels. The response to a white saber core comes from its colored rim.
float3 emitter(float3 rgb)
{
    float top = peak(rgb);
    float chroma = top - min(rgb.r, min(rgb.g, rgb.b));
    return rgb * (smoothstep(0.66, 0.98, top) *
                  (0.08 + 0.92 * smoothstep(0.12, 0.57, chroma)));
}

float3 glowAt(float2 uv)
{
    // Fractional offsets use bilinear filtering to cover a wider footprint.
    float2 d = invSize * 1.5;
    float3 inner = emitter(colorAt(uv + d)) + emitter(colorAt(uv - d)) +
                   emitter(colorAt(uv + float2(d.x, -d.y))) +
                   emitter(colorAt(uv + float2(-d.x, d.y)));
    float2 r = invSize * 3.5;
    float3 outer = emitter(colorAt(uv + float2(r.x, 0.0))) +
                   emitter(colorAt(uv - float2(r.x, 0.0))) +
                   emitter(colorAt(uv + float2(0.0, r.y))) +
                   emitter(colorAt(uv - float2(0.0, r.y)));
    return inner * 0.16 + outer * 0.09;
}

// A planar slope cancels in an opposing pair in projected depth. Only
// concave depth changes produce darkening. Fade out before silhouettes.
float contact(float a, float b)
{
    float jump = max(abs(a), abs(b));
    return smoothstep(0.0015, 0.017, a + b) *
           (1.0 - smoothstep(0.028, 0.095, jump));
}

float depthAt(int2 p, int2 lastPixel)
{
    return depthMap.Load(int3(clamp(p, int2(0, 0), lastPixel), 0));
}

float4 PSMain(float4 pos : SV_Position) : SV_Target
{
    int2 pixel = int2(pos.xy);
    float4 src = scene.Load(int3(pixel, 0));
    if (amount <= 0.0) return src;

    float occlusion = 0.0;
    float coverage = 0.82;
    [branch] if (hasDepth > 0.5)
    {
        float z = depthMap.Load(int3(pixel, 0));
        // Cleared background and flat menu planes must not acquire AO.
        if (!(z > 0.00001 && z < 0.999999)) return src;
        int2 lastPixel = int2(1.0 / invSize + 0.5) - int2(1, 1);
        float scale = rcp(max(1.0 - z, 0.0001));
        float4 nearZ = float4(depthAt(pixel + int2(2, 0), lastPixel),
                              depthAt(pixel - int2(2, 0), lastPixel),
                              depthAt(pixel + int2(0, 2), lastPixel),
                              depthAt(pixel - int2(0, 2), lastPixel));
        float4 farZ = float4(depthAt(pixel + int2(3, 3), lastPixel),
                             depthAt(pixel - int2(3, 3), lastPixel),
                             depthAt(pixel + int2(3, -3), lastPixel),
                             depthAt(pixel - int2(3, -3), lastPixel));
        float4 a = (z - nearZ) * scale;
        float4 b = (z - farZ) * scale;
        occlusion = 0.30 * (contact(a.x, a.y) + contact(a.z, a.w)) +
                    0.20 * (contact(b.x, b.y) + contact(b.z, b.w));
        float4 variation = max(abs(a), abs(b));
        float relief = max(max(variation.x, variation.y), max(variation.z, variation.w));
        coverage = 0.50 + 0.50 * smoothstep(0.0002, 0.005, relief);
    }

    float2 uv = pos.xy * invSize;
    float2 dx = float2(invSize.x, 0.0);
    float2 dy = float2(0.0, invSize.y);
    float y = luma(src.rgb);
    float w = luma(colorAt(uv - dx));
    float e = luma(colorAt(uv + dx));
    float n = luma(colorAt(uv - dy));
    float s = luma(colorAt(uv + dy));
    float lo = min(y, min(min(w, e), min(n, s)));
    float hi = max(y, max(max(w, e), max(n, s)));
    float contrast = hi - lo;

    // Protect single-pixel strokes (subtitles, reticles and HUD outlines),
    // including overlays that leave the previous scene depth in place.
    float2 stroke = max(min(float2(y - w, y - n), float2(y - e, y - s)),
                        min(float2(w - y, n - y), float2(e - y, s - y)));
    float protect = smoothstep(0.115, 0.34, max(stroke.x, stroke.y));
    float2 gradient = float2(e - w, s - n);
    float mag2 = max(dot(gradient, gradient), 0.00001);
    float diagonal = saturate(abs(2.0 * gradient.x * gradient.y) / mag2);
    float2 tangent = float2(-gradient.y, gradient.x) * rsqrt(mag2);
    float2 offset = tangent * invSize * 0.83;
    float3 along = (colorAt(uv + offset) + colorAt(uv - offset)) * 0.5;
    float aa = 0.56 * diagonal * smoothstep(0.055, 0.23, contrast);
    float3 rgb = lerp(src.rgb, along, aa);

    // Recover fine detail on low-contrast textures, not on AA edges.
    float residual = y - 0.25 * (w + e + n + s);
    float detail = clamp(residual * 0.38, -0.022, 0.022) *
                   (1.0 - smoothstep(0.10, 0.28, contrast));
    float toe = 1.0 - y;
    float curve = toe * (0.32 * (y - 0.39) + 0.17 * toe * toe * toe * toe);
    float gain = (1.0 + curve + detail / max(y, 0.12)) * (1.0 - 0.22 * occlusion);
    rgb *= min(gain, rcp(max(peak(rgb), 0.001)));
    rgb += (1.0 - rgb) * glowAt(uv) * 0.26;
    return float4(lerp(src.rgb, saturate(rgb), saturate(amount) * coverage *
                       (1.0 - protect)), src.a);
}
