// SPDX-License-Identifier: GPL-3.0-or-later
// User-only test. All story content comes from the supplied install.
#include "campaign.hpp"
#include "appearance.hpp"
#include <iostream>
#include <stdexcept>
namespace {
void require(bool condition,const char* problem) {if(!condition)throw std::runtime_error(problem);}
}
void test_campaign_pc(const std::filesystem::path& root) {
    using namespace k1;
    auto db=std::make_shared<Resources>(root);
    auto rules=load_rules(*db);
    auto first=load_module(root,"end_m01aa",db.get());
    Appearance look(*db);
    {
        const auto origin=rules.choices.at(2);
        auto hero=new_character(rules,origin.profession,rules.classes[origin.profession].recommended);
        Campaign g(db,Module{},hero,origin,"Test",look.player(origin.profession,origin.gender));
        g.begin();
        ObjectSpawn actor;actor.kind=ObjectKind::Creature;actor.hp=actor.max_hp=20;
        auto id=g.add(actor);g.story.party.push_back(id);
        require(g.adjusted_damage(g.player,11)==11,"Normal damage");
        g.difficulty=0;
        require(g.adjusted_damage(id,11)==5&&g.adjusted_damage(g.player,1)==0,"Easy damage");
        g.difficulty=2;
        require(g.adjusted_damage(g.player,11)==16&&g.adjusted_damage(g.area,11)==11,"Difficult damage");
        g.difficulty=1;
        auto& pc=g.entities.at(g.player);
        auto& ally=g.entities.at(id);ally.pose.x=32;ally.max_force=20;ally.force=0;
        g.damage(g.player,1000,0);
        require(pc.dying&&g.leader==id&&!g.can_save(),"Downed leader handoff");
        for(int i=0;i<19;++i)g.tick(.25f);
        require(pc.dying&&ally.force>0&&ally.force<=5,"Recovery delay or Force regeneration");
        g.tick(.25f);g.tick(.25f);
        require(!pc.dying&&pc.hp>0&&pc.pose.x>27&&g.can_save(),"Party recovery");
        g.damage(g.player,1000,0);g.damage(id,1000,0);
        for(int i=0;i<28;++i)g.tick(.25f);
        require(pc.dying&&ally.dying&&!g.can_save(),"Total party defeat");
    }
    {
        // A moving NPC must enter a thin scripted region exactly once,
        // even if the whole width is traversed in one simulation step.
        auto origin=rules.choices.at(2);
        auto hero=new_character(rules,origin.profession,rules.classes[origin.profession].recommended);
        auto scene=load_module(root,"sta_m45ad",db.get());
        Campaign g(db,Module{},hero,origin,"Test",look.player(origin.profession,origin.gender));
        g.begin();g.module=std::move(scene);
        ObjectSpawn runner;runner.kind=ObjectKind::Creature;runner.hp=runner.max_hp=50;runner.pose={0,0};
        auto id=g.add(runner);
        ObjectSpawn goal;goal.kind=ObjectKind::Waypoint;goal.pose={4,0};
        auto end=g.add(goal);
        ObjectSpawn area;area.kind=ObjectKind::Trigger;area.pose={1,0};area.on_enter="sta_malak_drain";
        area.polygon={{1,-1},{1,1},{1.05f,1},{1.05f,-1}};
        auto trigger=g.add(area);
        unsigned entered=0;
        g.observer=[&](const std::string&,const ncs::Call& c){
            if(c.self==trigger && c.name=="GetEnteringObject")++entered;
        };
        using V=ncs::Value;
        ncs::Call call;call.self=id;call.name="ActionMoveToObject";
        call.args={V::obj(end),V::integer(1),V::real(.1f)};
        g.dispatch(call);
        for(unsigned i=0;i<25;++i)g.tick(.05f);
        require(entered==1&&g.get(id)->pose.x>3.85f&&g.faults.empty(),"Scripted NPC trigger crossing");
        auto before=g.pending();
        call.name="ActionStartConversation";
        call.args={V::obj(id),V::string("example")};
        g.dispatch(call);g.dispatch(call);
        require(g.pending()==before+1,"Duplicate dialogue from simultaneous hits");
        call.args[1]=V::string("next");
        g.dispatch(call);
        require(g.pending()==before+2,"Distinct queued conversation lost");
    }
    unsigned routes=0;
    for(auto origin:rules.choices){
        for(int branch=0;branch<2;++branch) {
            auto hero=new_character(rules,origin.profession,rules.classes[origin.profession].recommended);
            hero.recommend(rules,origin.profession,true);
            Campaign g(db,first,hero,origin,"Tester",look.player(origin.profession,origin.gender));
            g.begin();
            require(g.movies.size()==1 && g.movies.front()=="01A","Opening movie not requested");
            require(!g.talk.cursor.active,"Conversation began during movie");
            auto stamp=g.now;
            g.tick(.25f);
            require(stamp==g.now,"Game clock advanced while playing a movie");
            g.movies.pop_front();
            bool movie_dialog=false,spoken=false,choice=false;
            unsigned exchanges=0;
            for(int i=0;i<360;++i) {
                g.tick(.1f);
                auto& d=g.talk;
                if(!d.cursor.active||d.paused) {
                    if(choice&&!d.cursor.active)break;
                    continue;
                }
                require(d.speaker!=0,"Invalid dialogue speaker");
                if(d.data.resref=="m01aa_c01")movie_dialog=true;
                if(!d.voice.empty() && !d.caption.empty())spoken=true;
                bool choose=d.responses.size()>1;
                g.reply(choose&&!choice?static_cast<std::size_t>(branch):0);
                choice=choice||choose;
                ++exchanges;
            }
            require(movie_dialog&&spoken&&choice&&exchanges>=6,"Opening conversation missing");
            require(!g.talk.cursor.active && g.story.numbers.at("end_trasktalk")==1,"Opening quest did not advance");
            require(g.scripts_run<3000,"Ambient animation recurred without waiting");
            if(!g.faults.empty())throw std::runtime_error(g.faults.begin()->first);
            if(!g.missing.empty())throw std::runtime_error("Unhandled opening command: "+g.missing.begin()->first);
            ++routes;
        }
    }
    std::cout<<routes<<" player/response paths through opening conversation passed.\n";
}
