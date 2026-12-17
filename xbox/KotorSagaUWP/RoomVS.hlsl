// SPDX-License-Identifier: GPL-3.0-or-later
cbuffer Camera : register(b0) {
    row_major float4x4 viewProj;
    float4 eyeTime;
    float4 flags;
};
cbuffer Actor : register(b1) {
    float4 pivotTurn;
    float4 offsetYaw;
    float4 feedback;
    float4 clipInfo;
};
Buffer<float4> motion : register(t0);
float2 turnXY(float2 p, float yaw) {
    float c=cos(yaw),s=sin(yaw);
    return float2(c*p.x+s*p.y,c*p.y-s*p.x);
}
struct InVertex {
    float3 p:POSITION; float3 n:NORMAL; float2 uv:TEXCOORD0;
    float4 color:COLOR0; float kind:TEXCOORD1;
};
struct OutVertex {
    float4 pos:SV_POSITION; float3 p:TEXCOORD0; float3 n:TEXCOORD1;
    float2 uv:TEXCOORD2; float3 color:COLOR0; nointerpolation float kind:TEXCOORD3;
};
OutVertex main(InVertex v,uint vertexID:SV_VertexID) {
    OutVertex o;
    float3 p=v.p,n=v.n;
    if(v.kind>=10 && flags.y<.5) {
        p-=pivotTurn.xyz;
        if(clipInfo.w>=2) {
            uint frames=(uint)clipInfo.w;
            uint vertex=vertexID-(uint)clipInfo.x;
            uint stride=(uint)clipInfo.y;
            uint frame0=min((uint)clipInfo.z,frames-1);
            uint frame1=(frame0+1==frames)?0:frame0+1;
            uint a=2*(frame0*stride+vertex), b=2*(frame1*stride+vertex);
            float alpha=frac(clipInfo.z);
            float3 delta=4*lerp(motion[a].xyz,motion[b].xyz,alpha);
            p+=float3(turnXY(delta.xy,offsetYaw.w),delta.z);
            n=lerp(motion[a+1].xyz,motion[b+1].xyz,alpha);
            n.xy=turnXY(n.xy,offsetYaw.w);
        }
        p.xy=turnXY(p.xy,pivotTurn.w);
        p+=pivotTurn.xyz+offsetYaw.xyz;
        n.xy=turnXY(n.xy,pivotTurn.w);
    }
    if(flags.y>0.5 && (v.kind==7 || v.kind==8)) {
        // Both sides are clear before the walker reaches the threshold.
        float d=length(float2(max(abs(eyeTime.x)-1.9,0),eyeTime.y+6));
        p.x+=sign(p.x)*2.13*(1-smoothstep(0.85,3.25,d));
    }
    o.pos=mul(float4(p,1),viewProj);
    o.p=p; o.n=n; o.color=v.color.rgb; o.uv=v.uv; o.kind=v.kind;
    if(v.kind==10) o.kind+=clamp(feedback.x,-1.0,1.0);
    return o;
}
