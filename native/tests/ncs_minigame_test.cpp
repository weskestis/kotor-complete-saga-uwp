// SPDX-License-Identifier: GPL-3.0-or-later
#include "campaign.hpp"
#include "minigame.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

void test_minigames_pc(const std::filesystem::path& root) {
    using namespace k1;
    auto db=std::make_shared<Resources>(root);
    auto rules=load_rules(*db);
    auto origin=rules.choices.front();
    auto player=new_character(rules,origin.profession,rules.classes.at(origin.profession).recommended);
    auto check=[](bool ok,const char* message){if(!ok)throw std::runtime_error(message);};
    auto play=[&](std::string area,std::string destination,bool lose=false,bool practice=false) {
        Campaign game(db,load_module(root,area,db.get()),player,origin,"Test",130);
        game.code=area;
        game.story.numbers["k_kotor_master"]=10;
        if(practice)game.story.flags["k_hk47_simulation"]=1;
        bool ended=false,boost=false,obstacle=false;
        game.interface_command=[&](const ncs::Call& c){
            if(c.name=="EndGame")ended=true;
            return c.result==ncs::Kind::Void;
        };
        game.observer=[&](const std::string& script,const ncs::Call&){
            boost|=script=="accelpad";obstacle|=script=="obstacle";
        };
        Minigame mini;
        game.begin();
        mini.open(game);
        check(mini.active(),"Missing PC minigame");
        const auto& h=mini.view();
        check(h.race==(area!="m12ab")&&h.fov>0&&h.far_clip>h.near_clip,"Minigame parameters");
        Geometry geometry=load_geometry(*db,game.module.area);
        auto before=geometry.indices.size();
        mini.append(geometry);
        check(!geometry.instances.empty()&&geometry.indices.size()>before,"Missing follower geometry");
        bool pressed=false;
        constexpr float dt=1.f/30;
        for(int i=0;i<3600&&game.transition.module.empty()&&!ended;++i) {
            float x=0,y=0;
            bool fire=!lose;
            if(h.race)fire=!pressed&&(h.message=="Shift up"||h.gear==0);
            else if(!lose){
                // Drive the ordinary stick input toward a nearby target. No
                // writes to fighter health, death events or progress globals.
                float dx=h.aim.x-h.eye.x,dy=h.aim.y-h.eye.y,dz=h.aim.z-h.eye.z;
                float best=1.e10f;
                for(auto& point:h.targets){
                    float range=std::max(.001f,std::hypot(point.x,point.y,point.z));
                    float score=range*.002f-(dx*point.x+dy*point.y+dz*point.z)/range;
                    if(score>=best)continue;
                    best=score;
                    x=12*std::remainder(std::atan2(point.x,point.y)-std::atan2(dx,dy),6.2831853f);
                    y=12*(std::atan2(point.z,std::hypot(point.x,point.y))-std::atan2(dz,std::hypot(dx,dy)));
                }
            }
            mini.tick(dt,x,y,fire);
            game.tick(dt);
            if(i%30==0)mini.pose(geometry);
            pressed=fire;
        }
        check(game.faults.empty()&&game.missing.empty(),"Minigame script error");
        check(game.transition.module==destination&&ended==(lose&&!practice),"Minigame outcome");
        if(practice)check(game.transition.waypoint=="K_MINI_GAME"&&!game.story.flags["k_hk47_simulation"],
                          "Turret simulation return");
        if(h.race){
            check(h.gear==6&&h.progress>.999f&&h.seconds>10&&h.seconds<110,"Race finish");
            if(area=="tar_m03mg")check(boost&&obstacle&&game.story.flags["tar_swoop_run"],"Race collisions");
        }else if(lose)check(h.hp<h.max_hp&&h.enemies==6,"Turret loss");
        else check(h.enemies==0&&game.transition.waypoint=="K_TARIS_DESTROYED","Turret victory");
    };
    play("tar_m03mg","tar_m03af");
    play("tat_m17mg","tat_m17ae");
    play("manm26mg","manm26ab");
    play("m12ab","ebo_m12aa");
    play("m12ab","",true);
    play("m12ab","ebo_m12aa",true,true);
}
