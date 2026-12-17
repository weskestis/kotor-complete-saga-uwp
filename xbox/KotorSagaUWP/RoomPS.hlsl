// SPDX-License-Identifier: GPL-3.0-or-later
cbuffer Camera : register(b0) {
    row_major float4x4 viewProj;
    float4 eyeTime;
    float4 flags;
};
Texture2D diffuseMap : register(t0);
SamplerState filtered : register(s0);
struct Fragment {
    float4 pos:SV_POSITION; float3 p:TEXCOORD0; float3 n:TEXCOORD1;
    float2 uv:TEXCOORD2; float3 color:COLOR0; nointerpolation float kind:TEXCOORD3;
};
float hash(float2 p) {
    float3 h=frac(p.xyx*float3(.1031,.1030,.0973));
    h+=dot(h,h.yzx+33.33);
    return frac((h.x+h.y)*h.z);
}
float noise(float2 p) {
    float2 s=floor(p), t=frac(p); t=t*t*(3-2*t);
    return lerp(lerp(hash(s),hash(s+float2(1,0)),t.x),
                lerp(hash(s+float2(0,1)),hash(s+1),t.x),t.y);
}
float clouds(float2 p) {
    return .5*noise(p)+.28*noise(p*2.1+1)+.15*noise(p*4.13)+.07*noise(p*8.25);
}
float starfield(float2 s) {
    float h=hash(floor(s));
    float2 d=frac(s)-.5;
    return smoothstep(.94,1,h)*(1-smoothstep(.01,.14,dot(d,d)));
}
float3 horizon(float3 ray) {
    // A distant world, stars and atmospheric rim remain fixed as the player moves.
    float2 q=ray.xz/max(ray.y,.09);
    float2 d=q-float2(-.24,-.74);
    float r=length(d)-.851;
    float3 blue=float3(.12,.58,1);
    float3 sky=float3(.009,.019,.065)+float3(.19,.085,.28)*clouds(q*8)*exp(-abs(q.y-q.x*.26)*4);
    sky+=starfield(q*88)+.35*starfield(q*195);
    float2 st=q*float2(9,42);
    float band=clouds(st+clouds(q*12)*2);
    float3 sea=lerp(float3(.018,.074,.18),float3(.35,.78,.93),band*band*1.65);
    sea*=.25+.75*smoothstep(-.7,.43,q.x+q.y);
    float3 result=lerp(sea,sky,smoothstep(-.002,.002,r));
    result+=blue*(exp(-abs(r)*25)*.77+exp(-abs(r)*230)*1.4);
    float sun=length((q-float2(.285,.039))*float2(1,1.4));
    return result+float3(1,.56,.21)*(2.4*exp(-sun*45)+.58*exp(-sun*8));
}
float3 globe(float3 p,float3 v,float t) {
    float3 r=normalize(p-float3(0,1.4,2.28));
    float edge=1-saturate(dot(r,v));
    float2 uv=float2(atan2(r.y,r.x)/6.283185+t*.035,asin(clamp(r.z,-1,1))/3.141593);
    float2 g=abs(frac(uv*float2(24,12)+.5)-.5);
    float lat=1-smoothstep(.015,.055,min(g.x,g.y));
    float land=smoothstep(.47,.55,clouds(uv*float2(11,9)));
    float scan=exp(-36*abs(frac(t*.27)*2-1-r.z));
    float glow=lat*.30+land*.41+edge*edge*.8+scan*.47;
    return float3(.015,.12,.18)+float3(.16,.93,1.13)*glow+pow(edge,5)*.4;
}
float3 monitor(float2 uv,float t) {
    float2 a=uv*float2(13,8);
    float n=hash(floor(a));
    float2 r=frac(a);
    float stripe=step(.31,n)*step(r.x,.75)*step(r.y,.43);
    float sweep=saturate(1-abs(frac(uv.y+t*.28)-.5)*22);
    return float3(.015,.09,.14)+stripe*lerp(float3(.17,.84,.93),float3(1,.49,.09),step(.84,n))*(.5+n*.6)+sweep*.14;
}
float3 lightAt(float3 p,float3 n,float3 v,float3 source,float3 tint) {
    float3 l=source-p;
    float d2=max(.001,dot(l,l));
    l*=rsqrt(d2);
    float spec=pow(saturate(dot(n,normalize(l+v))),32);
    return tint*(.22+.78*saturate(dot(l,n))+spec*1.8)/(1+d2*.37);
}
float4 main(Fragment f):SV_TARGET {
    float3 p=f.p, delta=eyeTime.xyz-p;
    float3 v=normalize(delta),n=normalize(f.n);
    if(dot(v,n)<0)n=-n;
    float t=eyeTime.w;
    if(flags.y<.5) {
        if(f.kind==14)return float4(f.color,1);
        float4 surface=flags.x>.5?diffuseMap.Sample(filtered,f.uv):float4(f.color,1);
        float3 albedo=surface.rgb;
        float key=saturate(dot(n,normalize(float3(.34,.49,.84))));
        float3 lit=albedo*(.59+.32*key+.22*saturate(dot(n,v)));
        if(f.kind>=12) {
            float3 edgeTint=f.kind==12?float3(1,.05,.02):float3(.04,.42,1);
            lit=lerp(edgeTint,float3(1,1,1),smoothstep(.42,.86,dot(n,v)));
        } else if(f.kind>=9) {
            float flash=f.kind-10;
            float3 tint=flash>0?float3(1,.17,.04):float3(1,.95,.81);
            lit=lerp(lit,tint,saturate(abs(flash))*.68);
        }
        float alpha=f.kind==1?surface.a:1.0;
        return float4(lerp(lit,float3(.075,.11,.18),smoothstep(25,120,length(delta))*.65),alpha);
    }
    if(f.kind==4)return float4(horizon(-v),1);
    if(f.kind==6)return float4(globe(p,v,t),1);
    if(f.kind==5)return float4(monitor(f.uv,t),1);
    if(f.kind==3 || f.kind==8)return float4(f.color*1.08,1);
    if(f.kind==9) {
        float flow=sin(p.z*15-t*3+p.x*3)*.13+sin(p.z*43+t*5)*.05;
        return float4(float3(.19,.78,1)*(.96+flow)+pow(saturate(dot(n,v)),5)*.42,1);
    }
    float rear=1-smoothstep(-6.5,-5.4,p.y);
    float3 base=f.color;
    float2 edge=min(f.uv,1-f.uv);
    float shadow=1;
    float3 sheen=0;
    float r=length(p.xy-float2(0,1.4));
    if(f.kind==2 && n.z>.8) {
        float2 panel=abs(frac(p.xy*float2(.5,1)+.5)-.5);
        float gap=min(panel.x*2,panel.y);
        float seam=smoothstep(.004,.019,gap);
        float ring=abs(r-2.82);
        base*=.29+.48*seam+.06*hash(floor(p.xy*float2(.5,1)+.5));
        base+=float3(.46,.25,.055)*(1-smoothstep(.03,.05,ring));
        float ax=abs(p.x);
        float d=min(r-1.06,length(max(abs(float2(ax-4.5,p.y-1.4))-float2(1.21,.71),0)));
        shadow=.18+.82*smoothstep(0,.85,d);
        float3 reflection=reflect(-v,n);
        float2 bounce=p.xy+reflection.xy*(4.8/max(reflection.z,.08));
        float lampDist=abs(abs(bounce.x)-2.45);
        sheen=float3(.46,.67,.87)*(.07+exp(-lampDist*2.1)*.58)*pow(1-saturate(dot(n,v)),2);
        sheen+=float3(.06,.29,.41)*exp(-abs(ax-1.53)*4);
    } else {
        base*=.82+.18*smoothstep(0,.025,min(edge.x,edge.y));
    }
    float3 cyan=float3(.21,.82,1), gold=float3(1,.48,.11);
    float3 ambiance=lerp(float3(.32,.44,.59),float3(.46,.31,.26),rear);
    float3 light=ambiance + .13*saturate(n.z);
    light+=lightAt(p,n,v,float3(0,1.4,2.3),cyan*2.2);
    light+=lightAt(p,n,v,float3(0,7.3,3.4),float3(.43,.78,1.1)*2);
    light+=lightAt(p,n,v,float3(0,-5,2.8),gold*1.56);
    light+=lightAt(p,n,v,float3(0,-12.3,2.1),cyan*2.4);
    float side=p.x<0?-1:1;
    light+=lightAt(p,n,v,float3(side*4.5,1.1,2.2),cyan*.89);
    light+=lightAt(p,n,v,float3(side*2.5,clamp(p.y,-5,7),4.72),float3(1,.88,.72)*1.46);
    light+=lightAt(p,n,v,float3(side*3.15,-9.1,2.45),gold*1.75);
    float3 col=(base*light+sheen)*shadow;
    col+=.015*hash(floor(p.xy*190+p.z*122));
    return float4(col,1);
}
