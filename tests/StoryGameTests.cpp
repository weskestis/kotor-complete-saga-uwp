// SPDX-License-Identifier: GPL-3.0-or-later
#include "StoryGame.hpp"
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

using namespace saga;
static void check(bool ok){if(!ok)throw std::runtime_error("Prologue check failed");}

int main(int argc,char** argv) {
    RoomLoad blank;
    check(!StoryGame::prepare({},blank,{}));
    const std::string records="K1S1\nO\ta1\tplaceable\tlocker\tbox1\tBox\tbox\t\t\t1\t2\t3\t0\t0\t0\t0\t\n"
                              "D\tstart\t0\tGuide\t\t\tHello\nEND\n";
    GameFiles partial;
    partial.files.push_back({"Data/campaign.k1s",[records]{return std::make_unique<std::istringstream>(records);}});
    bool rejected=false;
    try{StoryGame::prepare(partial,blank,{});}catch(const std::runtime_error&){rejected=true;}
    check(rejected);
    // The optional integration run uses only a local player's own data.
    if(argc==1)return 0;
    const auto root=std::filesystem::path(argv[1]).lexically_normal();
    std::string report;
    auto files=portalGameFiles((root.filename().empty()?root.parent_path():root).parent_path(),1,&report);
    std::cout<<report<<"\n";
    auto scene=loadRoom(files,1,0,0);
    auto game=StoryGame::prepare(files,scene,{});
    check(game && scene.warning.empty());
    for(int role=0;role<3;++role) {
        auto run=role?StoryGame::prepare(files,scene=loadRoom(files,1,0,0),{}):game;
        RoomWalker w;w.reset(scene.room.walk,scene.room.startingFaces);
        run->enter(w);
        const auto& view=run->hud();
        auto tick=[&](StoryInput pad){run->tick(w,1.f/60.f,pad);};
        const auto choose=[&](int index){
            StoryInput input;input.change=1;
            for(int i=0;i<12 && view.selected!=index;++i)tick(input);
            check(view.selected==index);
            input.change=0;input.use=true;tick(input);
        };
        choose(0);choose(role);
        check(run->takeMovie()=="intro" && !run->voice().empty());
        int pages=0;bool completed=false;
        for(int frame=0;frame<36000 && !completed;++frame) {
            if(!view.title.empty()){
                if(view.title.find("complete")!=std::string::npos){completed=true;break;}
                check(++pages<200 && view.title!="Defeated");
                int idx=0;
                for(std::size_t i=0;i<view.choices.size();++i) {
                    const auto& text=view.choices[i];
                    for(auto* key:{"View starboard","Overload","Use the escape","sooner we"})
                        if(text.find(key)!=std::string::npos)idx=static_cast<int>(i);
                }
                choose(idx);continue;
            }
            StoryInput in;in.guide=true;in.sprint=true;
            if(!view.enemy.empty()){
                in.use=view.prompt.find("Auto")==std::string::npos;
                in.heal=view.health<=12 && view.medpacks>0;
            }else in.use=view.prompt.rfind("A ",0)==0 && view.distance<2.25f;
            tick(in);
        }
        check(completed && run->taris() && run->takeMovie()=="escape");
        std::cout<<"Completed prologue, class "<<role<<", "<<pages<<" pages\n";
    }
}
