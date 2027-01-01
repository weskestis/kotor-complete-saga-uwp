// SPDX-License-Identifier: GPL-3.0-or-later
#include "animation.hpp"
#include "campaign.hpp"
#include "combat_view.hpp"
#include "materials.hpp"
#include <cmath>
#include <stdexcept>

namespace {
void require(bool condition,const char* why) {
    if(!condition) throw std::runtime_error(why);
}
}
void test_combat_view_pc(const std::filesystem::path& root) {
    using namespace k1;
    auto db=std::make_shared<Resources>(root);
    const auto rules=load_rules(*db);
    const auto origin=rules.choices.front();
    auto hero=new_character(rules,origin.profession,rules.classes[origin.profession].recommended);
    Campaign game(db,{},hero,origin,"Tester",0);
    const std::vector<Id> actors{Campaign::player,game.add({}),game.add({})};
    const std::vector<ModelSpec> specs{
        {"pmbam","","pmhc01","","w_lghtsbr_001"},
        {"pmbam","","pmhc01","","w_lghtsbr_002"},
        {"pmbam","","pmhc01","","w_blstrpstl_001"}};
    Geometry scene;
    append_models(scene,*db,{{specs[0],{}},{specs[1],{{0,1.6f,0},3.14159265f}},
                              {specs[2],{{0,-5,0}}}});
    CombatView combat;
    combat.prepare(*db,scene,specs,actors);
    require(scene.textures.count("w_lsabreblue01") && scene.textures.count("w_lsabrered01") &&
            scene.textures.count("fx_laser_01"),"Weapon and projectile textures");
    const auto reset=scene.instances;
    auto frame=[&](double time) {
        game.now=time;
        std::copy(reset.begin(),reset.end(),scene.instances.begin());
        for(auto& i:scene.instances) i.clip="pause1";
        combat.pose(game,scene,actors,specs);
    };
    auto& p=scene.instances[0];
    auto& victim=scene.instances[1];
    auto& gun=scene.instances[2];
    auto bladeLength=[&]() {
        const auto& rig=scene.rigs.front();
        MotionState cursor;
        std::vector<Bone> palette(rig.motion->count());
        rig.motion->sample(p,0,cursor,palette.data());
        float largest=0;
        for(const auto& section:scene.sections) {
            if(section.object!=0 || section.base!="w_lsabreblue01") continue;
            Position start;
            for(unsigned j=0;j<section.count;++j) {
                const auto index=scene.indices.at(section.start+j);
                const auto& link=rig.motion->influences().at(index-rig.first);
                auto point=palette.at(link.nodes[0]).point(scene.vertices.at(index));
                if(j==0) start=point;
                const auto delta=materials::sub(point,start);
                largest=std::max(largest,std::sqrt(materials::dot(delta,delta)));
            }
        }
        return largest;
    };
    frame(0);
    require(p.weaponClip=="off" && bladeLength()<.001f,"Idle lightsaber blade");
    game.entities.at(actors[0]).target=actors[1];
    combat.strike(actors[0],actors[1],1,false,false,1);
    frame(1.1);
    require(p.weaponClip=="powerup" && p.clip=="c2a1" && !p.loop && bladeLength()<.3f,"Melee attack and activation");
    combat.prepare(*db,scene,specs,actors);
    frame(2.28);
    require(p.weaponClip=="powered" && p.bursts.size()>=2 && victim.clip=="c2d1" &&
            bladeLength()>.95f,"Timed melee hit");
    combat.strike(actors[0],actors[1],4,false,false,4);
    frame(4.94);
    require(p.clip=="c2a2" && p.bursts.empty() && victim.clip=="c2p2","Melee variant and parry");
    game.entities.at(actors[0]).target=0;
    frame(6.25);
    require(p.weaponClip=="powerdown","Blade deactivation");
    combat.strike(actors[2],actors[1],1,true,false,7);
    frame(7.31);
    require(p.weaponClip=="off" && gun.clip=="b5a1" && gun.bursts.size()==2,"Ranged attack");
    const auto& bolt=gun.bursts.back();
    require(bolt.texture=="fx_laser_01" && bolt.start.y<bolt.end.y &&
            bolt.color.x>bolt.color.z && bolt.size>0,"PC ammunition model");
    materials::Particles particles;
    particles.draw(scene.emitters,scene.instances,{1,-8,1},{1,0,0},{0,0,1},{0,1,0},1);
    require(particles.vertices.size()>=12 && particles.draws.size()>=2,"Ranged sprite geometry");
    for(auto& v:particles.vertices)
        require(std::isfinite(v.position.x+v.position.y+v.position.z),"Invalid projectile vertex");
    combat.visual(actors[1],16,0,8);
    frame(8.14);
    require(!victim.bursts.empty() && victim.bursts.front().texture=="fx_white","Healing effect");
    frame(12);
    require(victim.bursts.empty() && gun.bursts.empty() && p.bursts.empty(),"Expired effects");
    combat.lightsaber(actors[0],true);
    frame(13);
    require(p.weaponClip=="powered" && bladeLength()>.95f,"Scripted activation without transition");
    combat.lightsaber(actors[0],true,false,true);
    frame(14);
    require(p.weaponClip=="powerdown","Scripted blade transition");
    game.entities.at(actors[0]).target=actors[1];
    frame(15);
    require(p.weaponClip=="off" && bladeLength()<.001f,"Scripted blade remains off in combat");
    combat.lightsaber(actors[0],false);
    frame(16);
    require(p.weaponClip=="powered","Release scripted blade control");
    game.entities.at(actors[0]).target=0;
    game.entities.at(actors[0]).hp=game.entities.at(actors[0]).max_hp;
    p.clip="run";
    combat.pose(game,scene,actors,specs);
    require(p.clip=="runss" && p.clipTime==0,"Armed running cycle");
    p.origin.y+=.4f;
    p.clip="run";
    combat.pose(game,scene,actors,specs);
    require(p.clip=="runss" && p.clipTime>0 && p.clipTime<.3f,"Stride follows movement distance");
    const auto phase=p.clipTime;
    p.clip="run";
    combat.pose(game,scene,actors,specs);
    require(p.clipTime==phase,"No locomotion advance while stopped");
    // The long turquoise blade uses only the specialized blade node type.
    Geometry blades;
    append_model(blades,*db,{"pmbam","","pmhc01","","w_lghtsbr_008"},{});
    unsigned planes=0;
    for(const auto& section:blades.sections) if(section.base=="w_lsabreturq01") ++planes;
    require(planes==4 && blades.textures.count("w_lsabreturq01"),"Alternate blade model");
}
