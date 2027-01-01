// SPDX-License-Identifier: GPL-3.0-or-later
#include "geometry.hpp"
#include "archive.hpp"
#include "module.hpp"
#include "resources.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>

namespace k1 {
namespace {
float value(const TwoDA& table,std::size_t row,const char* key,float fallback,float lo,float hi) {
    if(!table.has(key)) return fallback;
    const auto& field=table.get(row,key);
    float n=0;
    auto parsed=std::from_chars(field.data(),field.data()+field.size(),n);
    if(parsed.ec!=std::errc{} || !std::isfinite(n)) return fallback;
    return std::clamp(n,lo,hi);
}
Position color(int packed) {
    const auto rgb=static_cast<std::uint32_t>(packed);
    return {float(rgb&255)/255.f,float((rgb>>8)&255)/255.f,float((rgb>>16)&255)/255.f};
}
} // namespace

void apply_environment(Geometry& scene,const Resources& db,const Module& module) {
    auto& env=scene.environment;
    env={};
    scene.grass.reset();
    std::size_t profile=0;
    if(module.has(module.area,2012)) {
        auto bytes=module.read(module.area,2012);
        archive::Gff g(archive::view(bytes),"ARE V3.2");
        profile=static_cast<std::size_t>(std::max(0,g.integer(0,"CameraStyle")));
        env.ambient=color(g.integer(0,"DynAmbientColor"));
        env.shadowOpacity=std::clamp(g.integer(0,"ShadowOpacity"),0,255)/255.f;
        const auto grass=g.ref(0,"Grass_TexName",false);
        const auto density=std::clamp(g.number(0,"Grass_Density"),0.f,12.f);
        if(!grass.empty() && density>0 && !module.rooms.empty()) {
            auto plants=std::make_shared<Grass>();
            plants->texture=grass;
            plants->size=std::clamp(g.number(0,"Grass_QuadSize",1),.1f,4.f);
            plants->wind=float(std::clamp(g.integer(0,"WindPower"),0,3));
            plants->scatter(db,module.rooms,density,{
                g.number(0,"Grass_Prob_LL",.25f),g.number(0,"Grass_Prob_LR",.25f),
                g.number(0,"Grass_Prob_UL",.25f),g.number(0,"Grass_Prob_UR",.25f)});
            if(!plants->patches.empty()) {
                if(!scene.textures.count(grass)) {
                    TextureSource source(db);
                    if(source.has(grass)) scene.textures.emplace(grass,source.find(grass));
                }
                if(scene.textures.count(grass)) scene.grass=std::move(plants);
            }
        }
        const bool night=g.integer(0,"IsNight")!=0;
        if(g.integer(0,night?"MoonFogOn":"SunFogOn")) {
            env.fog=color(g.integer(0,night?"MoonFogColor":"SunFogColor"));
            env.fogNear=std::max(0.f,g.number(0,night?"MoonFogNear":"SunFogNear"));
            env.fogFar=g.number(0,night?"MoonFogFar":"SunFogFar");
        }
    }
    if(db.has("camerastyle",2017)) {
        const auto table=db.table("camerastyle");
        if(profile<table.rows()) {
            env.distance=value(table,profile,"distance",3.2f,.5f,25.f);
            env.height=value(table,profile,"height",.45f,0.f,10.f);
            env.pitch=(value(table,profile,"pitch",83,15,155)-90)*.01745329252f;
            env.fov=value(table,profile,"viewangle",55,15,140);
        }
    }
    if(db.has("videoeffects",2017)) {
        const auto table=db.table("videoeffects");
        for(std::size_t i=0;i<table.rows() && i<256;++i) {
            VideoEffect effect;
            if(table.integer(i,"enablesaturation",1)) {
                effect.tint={value(table,i,"modulationred",1,0,8),
                             value(table,i,"modulationgreen",1,0,8),
                             value(table,i,"modulationblue",1,0,8)};
                effect.saturation=value(table,i,"saturation",1,0,2);
            }
            effect.scanNoise=table.integer(i,"enablescannoise",0)!=0;
            env.video.push_back(effect);
        }
    }
}
} // namespace k1
