// SPDX-License-Identifier: GPL-3.0-or-later
cbuffer Camera : register(b0) {
    row_major float4x4 viewProj;
    float4 eyeTime;
    float4 flags;
};
struct InVertex {
    float3 p:POSITION; float3 n:NORMAL; float2 uv:TEXCOORD0;
    float4 color:COLOR0; float kind:TEXCOORD1;
};
struct OutVertex {
    float4 pos:SV_POSITION; float3 p:TEXCOORD0; float3 n:TEXCOORD1;
    float2 uv:TEXCOORD2; float3 color:COLOR0; nointerpolation float kind:TEXCOORD3;
};
OutVertex main(InVertex v) {
    OutVertex o;
    float3 p=v.p;
    if(flags.y>0.5 && (v.kind==7 || v.kind==8)) {
        // Both sides are clear before the walker reaches the threshold.
        float d=length(float2(max(abs(eyeTime.x)-1.9,0),eyeTime.y+6));
        p.x+=sign(p.x)*2.13*(1-smoothstep(0.85,3.25,d));
    }
    o.pos=mul(float4(p,1),viewProj);
    o.p=p; o.n=v.n; o.color=v.color.rgb; o.uv=v.uv; o.kind=v.kind;
    return o;
}
