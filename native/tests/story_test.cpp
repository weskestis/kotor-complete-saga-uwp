// SPDX-License-Identifier: GPL-3.0-or-later
// Optional longer regression against a private English installation. This
// controller reads nearby poses to plan the next stick input. Only the live
// engine changes the player, quest state, inventory, gates and party roster.
#include "control.hpp"
#include "chargen.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace k1;
struct Replay {
    Session& session;
    Campaign& g;
    Control pad;
    unsigned films=0;
    Credits credits;
    bool roll=false,ended=false;
    explicit Replay(Session& s):session(s),g(*s.game),pad(s) {
        g.interface_command=[this](const ncs::Call& c){
            if(c.name=="StartCreditSequence"){roll=credits.begin(*g.db,c);return roll;}
            if(c.name=="IsCreditSequenceInProgress")return credits.active();
            if(c.name=="EndGame"){ended=!c.args.at(0).i;return true;}
            if(c.name=="GetLoadFromSaveGame")return false;
            if(pad.handle(c))return true;
            return c.name=="SetDialogPlaceableCamera"||c.name=="DoSinglePlayerAutoSave"||
                c.name=="SetLockHeadFollowInDialog"||c.name=="SetLockOrientationInDialog"||
                c.name.substr(0,5)=="Music"||c.name.substr(0,7)=="Ambient"||
                c.name.substr(0,11)=="SoundObject";
        };
        g.flush_interface();
    }
    ~Replay(){g.interface_command={};}
    void check(bool ok,const std::string& what) const {
        if(!ok)throw std::runtime_error("Controller replay at "+g.code+" / "+
            std::to_string(g.now)+" s / "+what+" (panel "+std::to_string(int(pad.panel))+")");
    }
    void frame(Buttons input={}){
        // The external video player consumes a film before the next game tick.
        if(ended)return;
        if(credits.active()){credits.tick(.05f);g.tick(.05f);return;}
        if(!g.movies.empty()){++films;g.movies.pop_front();}
        else {
            pad.step(input,.05f);
            if(g.talk.cursor.active && g.talk.data.resref=="sta_walkaway" && pad.elapsed>.4) {
                // The invisible speaker marks the lens. The departing player
                // is the listener and must remain in front of that lens.
                const auto& actor=g.entities.at(g.main_pc()).pose;
                const auto& view=pad.camera;
                const float x=actor.x-view.eye.x,y=actor.y-view.eye.y;
                check(x*std::sin(view.yaw)+y*std::cos(view.yaw)>.95f*std::hypot(x,y),
                      "Exit camera lost the walking player");
            }
        }
        check(pad.panel!=Panel::Dead,"party defeated");
    }
    void press(bool Buttons::*member){Buttons p;p.*member=true;frame(p);}
    void accept(){press(&Buttons::a);}
    void wait(int frames){
        while(frames-->0){
            Buttons b;
            b.menu=pad.panel==Panel::Roster||pad.panel==Panel::Tutorial;
            auto& d=g.talk;
            if(d.cursor.active&&!d.paused&&pad.elapsed>1)b.a=true;
            if(g.code=="tar_m02af"&&d.responses.size()>1&&d.selected+1<d.responses.size()){
                b.a=false;b.up=true;
            }
            frame(b);
        }
    }
    Id find(const std::string& tag,int n=0) const{
        auto id=g.find(tag,n);
        check(id!=0,"missing target "+tag);
        return id;
    }
    void face(Id id){
        auto& p=g.entities.at(g.leader).pose;
        auto& q=g.entities.at(id).pose;
        float a=std::atan2(q.x-p.x,q.y-p.y)-pad.yaw;
        a=std::atan2(std::sin(a),std::cos(a));
        for(int step=0;step<28&&std::abs(a)>.001f;++step){
            Buttons b;b.yaw=std::clamp(a/.1375f,-1.f,1.f);frame(b);
            a-=b.yaw*.1375f;
        }
        for(int i=0;i<20&&pad.target!=id;++i)press(&Buttons::rb);
    }
    void forward(int frames){Buttons p;p.forward=1;while(frames-->0)frame(p);}
    void direct(float dx,float dy){
        Buttons b;
        b.side=dx*std::cos(pad.yaw)-dy*std::sin(pad.yaw);
        b.forward=dy*std::cos(pad.yaw)+dx*std::sin(pad.yaw);
        frame(b);
    }
    void approach(Id id){
        int idle=0;
        for(int step=0;step<500;++step){
            if(g.busy()||pad.panel==Panel::Roster||pad.panel==Panel::Tutorial){
                if(g.talk.cursor.active&&g.talk.responses.size()>1)break;
                wait(8);continue;
            }
            auto goal=g.get(id);
            if(!goal)break;
            auto probe=*g.get(g.leader);
            auto p=probe.pose;probe.on_blocked.clear();
            if(std::hypot(goal->pose.x-p.x,goal->pose.y-p.y)<1.85f)break;
            if(g.advance(probe,goal->pose,.225f))
                direct((probe.pose.x-p.x)/.225f,(probe.pose.y-p.y)/.225f);
            else frame();
            auto& q=g.entities.at(g.leader).pose;
            if(std::hypot(q.x-p.x,q.y-p.y)<.01f){if(++idle>36)break;}else idle=0;
        }
    }
    void interact(const std::string& tag,int delay){
        auto id=find(tag);approach(id);face(id);
        check(pad.target==id,"cannot focus "+tag);
        accept();wait(delay);
    }
    void checkpoint(const std::filesystem::path& path){
        check(!g.busy()&&g.can_save(),"save unavailable");
        check(g.missing.empty()&&g.faults.empty(),"unhandled campaign command or script failure");
        g.save(path);
        std::cout<<"Controller checkpoint "<<g.code<<", level "<<g.get(g.player)->level()
                 <<", "<<g.get(g.player)->xp<<" XP\n"<<std::flush;
    }
    void use(Id item){
        if(!g.get(item)||g.busy()||pad.panel!=Panel::Play)return;
        press(&Buttons::y);
        if(pad.panel!=Panel::Inventory)return;
        auto it=std::find(pad.list.begin(),pad.list.end(),item);
        if(it!=pad.list.end()){
            auto steps=it-pad.list.begin();
            while(steps-->0)press(&Buttons::down);
            press(&Buttons::x);
        }
        if(pad.panel==Panel::Inventory)press(&Buttons::b);
    }
    void cast(int power){
        if(g.busy()||pad.panel!=Panel::Play)return;
        press(&Buttons::powers);
        if(pad.panel!=Panel::Abilities)return;
        auto it=std::find_if(pad.moves.begin(),pad.moves.end(),[&](auto& v){return v.power&&v.id==power;});
        if(it==pad.moves.end()){press(&Buttons::b);return;}
        auto steps=it-pad.moves.begin();
        while(steps-->0)press(&Buttons::down);
        accept();
    }
    void first_area(){
        wait(520);
        face(find("end_locker01"));forward(12);accept();
        check(pad.panel==Panel::Container,"initial locker");
        press(&Buttons::y);press(&Buttons::y);
        press(&Buttons::down);accept();press(&Buttons::down);accept();
        press(&Buttons::b);wait(450);
        press(&Buttons::right);
        auto first=find("end_door01");
        face(first);forward(31);accept();wait(200);face(first);forward(53);wait(250);
        forward(26);wait(320);
        auto lock=find("end_door02");
        approach(lock);wait(130);
        press(&Buttons::right);wait(40);approach(lock);face(lock);
        press(&Buttons::x);accept();wait(160);
        check(g.get(lock)->open,"opening security check");
        forward(32);wait(390);
        interact("end_door05",260);interact("end_door10_cut2",550);
        approach(find("end_door06",1));wait(520);
        // Follow the remaining boarders around the bend if they still
        // have cover from Trask at the end of the fight.
        for(auto tag:{"end_cut2_sith1","end_cut2_sith2","end_cut2_sith3","end_cut2_sith4",
                      "end_reinforce3","end_reinforce4"}){
            auto id=g.find(tag);
            auto enemy=g.get(id);
            if(!enemy||enemy->dying||!enemy->active||enemy->hp<1)continue;
            approach(id);
            if(g.get(id)&&!enemy->dying){
                face(id);
                if(g.get(id)&&!enemy->dying&&pad.target==id)accept();
                for(int i=0;i<60&&g.get(id)&&!enemy->dying;++i)wait(10);
            }
        }
        // A reinforcement can still be in combat on the far side of the room.
        // The last death script unlocks this door before the Jedi scene.
        auto gate=find("end_door16");
        approach(gate);
        for(int i=0;i<60&&g.get(gate)->locked;++i)wait(10);
        check(!g.get(gate)->locked,"bridge corridor still locked");
        interact("end_door16",650);interact("end_door08",540);
        // If the first attempt beat the last reinforcement death, the
        // bridge script requires interacting again after combat.
        if(!g.get(find("end_door08"))->open)interact("end_door08",540);
        // Trask speaks after the final bridge soldier falls.
        for(int i=0;i<80&&(g.busy()||g.get(g.player)->xp<1000);++i)wait(10);
        press(&Buttons::up);press(&Buttons::x);
        check(pad.panel==Panel::Training,"level up unavailable on bridge");
        press(&Buttons::up);press(&Buttons::up);accept();
        check(g.get(g.player)->level()==2,"level 2");
        // Walk around the bridge pit with analog input.
        constexpr float path[][2]={{30.8f,144.3f},{31.1f,148.3f},{32.7f,150.5f},{35.6f,150.8f},
            {37.5f,150},{38.7f,146.3f},{38.8f,142.1f},{39,137.2f}};
        for(auto& goal:path)for(int i=0;i<107;++i){
            if(g.busy()){wait(24);continue;}
            auto p=g.get(g.leader)->pose;
            auto dx=goal[0]-p.x,dy=goal[1]-p.y;
            auto dist=std::hypot(dx,dy);
            if(dist<.22f)break;
            direct(dx/dist,dy/dist);
        }
        face(find("end_door15"));accept();wait(160);
        interact("end_door19",300);
        interact("end_door10",35);
        if(g.code=="end_m01aa"){face(find("end_door10"));accept();}
        wait(290);
        check(g.code=="end_m01ab","starboard transition");
    }
    void second_area(){
        interact("end_sith03",180);interact("end_door01",340);
        press(&Buttons::y);press(&Buttons::x);wait(95);
        interact("FootLker",0);
        check(pad.panel==Panel::Container&&g.loot==find("FootLker"),"Wrong container near security terminal");
        press(&Buttons::y);wait(40);
        check(g.owned(g.main_pc(),"K_COMPUTER_SPIKE")!=0,"Lost computer spikes");
        auto terminal=find("end_comp02");approach(terminal);face(terminal);face(terminal);accept();
        check(g.talk.cursor.active&&g.talk.responses.size()>=2,"security panel");
        press(&Buttons::down);accept();wait(22);
        press(&Buttons::down);press(&Buttons::down);accept();wait(175);
        interact("end_door05",90);interact("end_door04",250);
        interact("end_pod",1410);
        check(g.code=="tar_m02af"&&films>=2,"pod and cinematic transitions");
    }
    void raid(){
        auto door=find("tar02_aptdoor");
        approach(door);face(door);accept();wait(120);
        if(g.code=="tar_m02af"){face(door);accept();}
        wait(1400);
        check(g.code=="tar_m02aa"&&g.story.party.size()==2,"apartment and party");
        check(g.talk.data.resref=="tar02_postraid","raid did not finish");
    }
};
}
void test_story_pc(const std::filesystem::path& root,const std::filesystem::path& temporary){
    using namespace k1;
    auto s=load_session(root);
    Chargen hero(*s.database,s.rules);
    hero.set_name("Tester");s.hero=hero.hero;s.choice=hero.choice;
    s.start(hero.name,hero.appearance(),[&](Entity& e){hero.apply(e);});
    const auto slot=temporary/"story.k1save";
    { Replay replay(s);replay.first_area();replay.checkpoint(slot); }
    s.resume(slot);
    { Replay replay(s);replay.second_area();replay.checkpoint(slot);replay.raid();replay.checkpoint(slot); }
    s.resume(slot);
    if(s.game->code!="tar_m02aa"||s.game->get(Campaign::player)->level()!=2)
        throw std::runtime_error("Story save lost party progress");
}


// Isolated encounter fixture. The player, gear and prior campaign choice
// are staged here. From room entry on, use ordinary controller inputs,
// including shield activations, healing, Force powers and dialogue.
static void test_group_entry(const std::filesystem::path& root){
    using namespace k1;
    auto s=load_session(root);
    Chargen c(*s.database,s.rules);
    auto block=load_module(root,"manm26ae",s.database.get());
    auto waypoint=block.find("from26c");
    if(!waypoint)throw std::runtime_error("Manaan arrival marker");
    auto origin=waypoint->pose;
    s.walk=load_walk(*s.database,block.area);
    s.game=std::make_unique<Campaign>(s.database,std::move(block),c.hero,
                                     s.rules.choices.at(c.choice),"Tester",c.appearance());
    auto& g=*s.game;
    ObjectSpawn ally;ally.kind=ObjectKind::Creature;ally.pose=origin;
    auto first=g.add(ally),second=g.add(ally);
    g.story.party={g.leader,first,second};
    g.get(g.leader)->pose=origin;
    Control controller(s);
    auto verify=[&]{
        for(auto id:g.story.party){
            auto& p=g.get(id)->pose;
            if(s.walk.surface({p.x,p.y,p.z})<0||std::abs(p.z-origin.z)<45.f)
                throw std::runtime_error("Party member remained below walkway");
        }
    };
    verify();
    g.get(second)->pose=origin;
    controller.reset_view();
    verify();
}

// Isolate controller targeting from the two complete fight replays. The
// captive's OnSpellCastAt script decides whether this stage allows release.
static void test_pod_target(const std::filesystem::path& root){
    using namespace k1;
    auto check=[](bool result,const char* message){if(!result)throw std::runtime_error(message);};
    auto s=load_session(root);
    Chargen c(*s.database,s.rules);
    s.hero=c.hero;s.choice=c.choice;
    s.game=std::make_unique<Campaign>(s.database,load_module(root,"sta_m45ad",s.database.get()),
                                      c.hero,s.rules.choices.at(c.choice),"Tester",c.appearance());
    auto& g=*s.game;
    g.code="sta_m45ad";
    auto& pc=*g.get(g.player);
    c.apply(pc);
    g.growth.grant_xp(g,190000);
    while(pc.level()<8&&g.growth.level_up(g,pc)){}
    g.growth.grant_jedi(g,pc,3);
    while(pc.level()<18&&g.growth.level_up(g,pc)){}
    pc.special_powers.push_back(49);
    auto weapon=g.add_item(g.player,"g_w_lghtsbr01");
    g.equip(g.player,weapon,16);
    g.begin();s.refresh(true);
    auto pod=g.find("sta_plc_captive5");
    auto object=g.get(pod);
    check(object&&Control::receives_power(*object),"Scripted pod absent");
    // State established by the first drain. The remaining captives share
    // the faction of their linked markers until the player frees them.
    g.story.numbers["k_end_malak_jedi_used"]=1;
    g.story.numbers["k_end_jedi_left"]=7;
    for(int i=2;i<=8;++i){
        auto active=g.get(g.find("sta_plc_captive"+std::to_string(i)));
        check(active!=nullptr,"Missing captive");
        active->faction=1;
    }
    auto where=object->pose;
    Position contact{where.x,where.y-8,where.z};
    check(s.walk.snap(contact),"No firing position on floor");
    pc.pose={contact.x,contact.y,contact.z,0,1,0};
    Control pad(s);
    auto press=[&](bool Buttons::*key){Buttons b;b.*key=true;pad.step(b,.05f);};
    bool fired=false;
    g.observer=[&](const std::string& script,const ncs::Call& call){
        if(script=="k_psta_castat"&&call.self==pod&&call.name=="GetLastSpell")fired=true;
    };
    press(&Buttons::powers);
    for(int j=0;j<20&&pad.target!=pod;++j)press(&Buttons::rb);
    check(pad.target==pod,"Cannot lock on to a pod");
    check(!pad.moves.empty()&&!pad.moves.front().power,"Physical attack row");
    press(&Buttons::x);
    check(pad.plan().empty(),"Pod must not accept a basic attack");
    for(std::size_t j=0;j<pad.moves.size()&&pad.moves[pad.row].id!=49;++j)press(&Buttons::down);
    check(pad.moves[pad.row].id==49,"Missing Throw Lightsaber");
    auto before=pc.force;
    press(&Buttons::x);
    check(pad.plan().size()==1&&pad.plan().front().target==pod,"Power failed to queue");
    press(&Buttons::b);
    for(int i=0;i<100&&!fired;++i)pad.step({},.05f);
    check(fired&&g.faults.empty(),"No pod spell callback");
    for(int i=0;i<105&&(!object->open||g.story.numbers["k_end_jedi_left"]==7||pc.force<before);++i)pad.step({},.05f);
    check(g.story.numbers["k_end_jedi_left"]==6&&object->faction==5&&object->open&&pc.force>=before,
          "Pod failed to release its captive after a controller throw");
    g.observer={};
}
static void test_fade_update(k1::Control&,k1::Campaign&);
static void test_door_bark(const std::filesystem::path& root){
    using namespace k1;
    auto s=load_session(root);
    Chargen c(*s.database,s.rules);
    s.hero=c.hero;s.choice=c.choice;
    s.game=std::make_unique<Campaign>(s.database,load_module(root,"sta_m45ac",s.database.get()),
                                      c.hero,s.rules.choices.at(c.choice),"Tester",c.appearance());
    auto& g=*s.game;
    g.code="sta_m45ac";
    auto& pc=*g.get(g.player);
    c.apply(pc);
    g.growth.grant_xp(g,190000);
    while(pc.level()<8&&g.growth.level_up(g,pc)){}
    g.growth.grant_jedi(g,pc,3);
    while(pc.level()<18&&g.growth.level_up(g,pc)){}
    auto weapon=g.add_item(g.player,"g_w_lghtsbr01");
    g.equip(g.player,weapon,16);
    g.begin();
    auto id=g.find("k45_door_malak");
    auto door=g.get(id);
    // This door is locked by the encounter script when the generators start.
    if(door)door->locked=true;
    if(!door||!g.bashable(id))throw std::runtime_error("Command center lock");
    for(auto& [other,e]:g.entities)
        if(other!=g.player&&(e.kind==ObjectKind::Trigger||e.kind==ObjectKind::Creature))
            e.active=false;
    pc.pose=door->pose;
    pc.pose.x-=1.7f;
    pc.pose.dir_x=1;pc.pose.dir_y=0;
    s.refresh(true);
    Control pad(s);
    pad.yaw=1.57079633f;
    pad.step({},.05f);
    if(pad.target!=id)throw std::runtime_error("Door target");
    g.fades.push_back({g.now,0,0,0,0,true});
    Buttons x;x.x=true;
    pad.step(x,.05f);
    for(int i=0;i<10&&!g.talk.cursor.active;++i)pad.step({},.05f);
    if(!door->locked||!g.talk.cursor.active)throw std::runtime_error("No lock message");
    // A speaker can stage an animation by queuing a pause, a timed
    // wait, and a resume during one invocation (e.g. the Taris mechanic).
    auto invoke=[&](const char* name,std::vector<ncs::Value> args){
        ncs::Call call;call.name=name;call.self=id;
        call.id=static_cast<std::uint16_t>(g.actions.find(name));
        call.result=g.actions.at(call.id).result;
        call.args=std::move(args);call.supplied=call.args.size();
        g.dispatch(call);
    };
    invoke("ActionPauseConversation",{});
    invoke("ActionWait",{ncs::Value::real(3.f)});
    invoke("ActionResumeConversation",{});
    Buttons a;a.a=true;
    for(int i=0;i<40;++i)pad.step(a,.05f);
    if(!g.talk.cursor.active||!g.talk.paused||pad.fade!=0)
        throw std::runtime_error("Staging wait skipped or scene hidden");
    for(int i=0;i<60;++i)pad.step({},.05f);
    if(g.talk.paused)throw std::runtime_error("Staging wait did not release");
    for(int i=0;i<80&&g.talk.cursor.active;++i)pad.step(a,.05f);
    for(int i=0;i<5;++i)pad.step({},.05f);
    pad.step(x,.05f);
    if(pc.target!=id)throw std::runtime_error("Second X failed to bash");
    for(int i=0;i<1200&&door->locked;++i)pad.step({},.05f);
    if(door->locked||!door->open||pc.target||!g.faults.empty())throw std::runtime_error("Bash failed");
    test_fade_update(pad,g);
}
static void test_fade_update(k1::Control& pad,k1::Campaign& g){
    // The second rescue dialogue can play early when skipping voice lines.
    // The previous dialogue scheduled a blackout five seconds in the future.
    auto cue=[&](const char* name,float delay){
        using V=k1::ncs::Value;
        k1::ncs::Call c;
        c.name=name;c.self=g.leader;
        c.id=static_cast<std::uint16_t>(g.actions.find(name));
        c.result=g.actions.at(c.id).result;
        c.args={V::real(delay),V::real(1),V::real(0),V::real(0),V::real(0)};
        c.supplied=c.args.size();
        g.dispatch(c);
    };
    auto frames=[&](int n){while(n-->0)pad.step({},.05f);};
    cue("SetGlobalFadeOut",5);
    frames(21);
    cue("SetGlobalFadeIn",1);
    frames(30);
    if(pad.fade<.4f||pad.fade>.6f)throw std::runtime_error("Fade interpolation");
    frames(160);
    if(pad.fade!=0)throw std::runtime_error("Stale fade after early dialogue");
    cue("SetGlobalFadeOut",0);
    cue("SetGlobalFadeIn",2);
    frames(30);
    if(pad.fade!=1)throw std::runtime_error("Fade lost before scheduled return");
    frames(32);
    if(pad.fade!=0)throw std::runtime_error("Fade did not return");
}
void test_endings_pc(const std::filesystem::path& root){
    test_group_entry(root);
    test_door_bark(root);
    test_pod_target(root);
    using namespace k1;
    for(int choice:{1,2}){
        auto s=load_session(root);
        Chargen c(*s.database,s.rules);
        s.hero=c.hero;s.choice=c.choice;
        s.game=std::make_unique<Campaign>(s.database,load_module(root,"sta_m45ad",s.database.get()),
                                          c.hero,s.rules.choices.at(c.choice),"Tester",c.appearance());
        auto& g=*s.game;
        g.code="sta_m45ad";
        auto& pc=*g.get(g.player);
        c.apply(pc);
        g.story.numbers["g_finalchoice"]=choice;
        g.growth.grant_xp(g,190000);
        auto level=[&]{
            LevelChoice manual;manual.ability=Str;
            auto options=g.growth.options(g,pc,-1,manual);
            for(int i=0;i<4&&options.feat_count;i++){
                bool added=false;
                for(auto id:{3,9,85,36,50,17,83,84,123,124,11,91,53}){
                    if(std::any_of(options.feats.begin(),options.feats.end(),[&](auto& feat){return feat.id==id;})){
                        manual.feats.push_back(id);added=true;break;
                    }
                }
                if(!added)break;
                options=g.growth.options(g,pc,-1,manual);
            }
            for(int i=0;i<5&&options.power_count;i++){
                bool added=false;
                for(auto id:{8,34,37,42,40,22,33,36,10,28,41,20,18,19,4}){
                    if(std::any_of(options.powers.begin(),options.powers.end(),[&](auto& spell){return spell.id==id;})){
                        manual.powers.push_back(id);added=true;break;
                    }
                }
                if(!added)break;
                options=g.growth.options(g,pc,-1,manual);
            }
            return g.growth.level_up(g,pc,-1,manual)||g.growth.level_up(g,pc);
        };
        while(pc.level()<8&&level()){}
        g.growth.grant_jedi(g,pc,3);
        while(pc.level()<20&&level()){}
        if(pc.level()!=20)throw std::runtime_error("Encounter fixture level");
        pc.alignment=choice==1?5:95;
        auto equip=[&](const char* ref,int slot){
            auto id=g.add_item(g.player,ref);
            g.equip(g.player,id,slot);
            if(!id||g.get(id)->equipped!=unsigned(slot))throw std::runtime_error(std::string("Encounter fixture equipment ")+ref);
            return id;
        };
        equip("g_w_lghtsbr01",16);equip("g_w_shortsbr01",32);equip(choice==1?"g_a_mstrrobe06":"g_a_mstrrobe07",2);
        equip("g_i_gauntlet07",8);equip("g_i_belt012",1024);equip(choice==1?"g_i_mask15":"g_i_mask22",1);
        auto shield=equip("g_i_frarmbnds09",128);
        auto heal=g.add_item(g.player,"g_i_medeqpmnt03",45);
        auto str=g.add_item(g.player,"g_i_adrnaline004",6);
        auto dex=g.add_item(g.player,"g_i_adrnaline005",6);
        auto shot=g.add_item(g.player,"g_i_cmbtshot003",6);
        g.begin();s.refresh(true);
        Replay r(s);
        auto boss=r.find("sta_45darthMalak");
        r.wait(41);r.interact("k45_door_malak",260);r.forward(49);r.wait(350);
        r.use(str);r.use(dex);r.use(shot);r.use(shield);r.cast(37);r.wait(61);
        r.approach(boss);r.wait(6);
        double lastStim=-100,lastSpeed=-100,lastShield=-100,lastHeal=-100;
        for(int round=0;round<800&&!r.ended&&!r.roll;++round){
            auto enemy=g.get(boss);
            if(g.code=="sta_m45ad"&&enemy&&!enemy->dying&&!g.busy()&&!g.restricted&&
               r.pad.panel==Panel::Play){
                if(pc.hp<160&&g.get(heal)&&g.now-lastHeal>1){
                    r.use(heal);lastHeal=g.now;
                }else if(g.reputation(&pc,enemy)<=10||pc.target==boss||enemy->target==pc.id){
                    if(g.now-lastShield>12&&g.get(shield)){r.use(shield);lastShield=g.now;}
                    if(g.now-lastStim>110&&g.get(str)){
                        r.use(str);r.use(dex);r.use(shot);lastStim=g.now;
                    }
                    if(!g.magic.stats(pc.id).attacks&&g.now-lastSpeed>8&&pc.force>=g.magic.cost(g,pc,37)){
                        r.cast(37);lastSpeed=g.now;r.wait(58);
                    }else if(!pc.target){
                        r.approach(boss);
                        if(!g.busy()&&g.get(boss)){
                            r.face(boss);
                            if(r.pad.target==boss&&!g.busy())r.accept();
                        }
                    }
                }
            }
            r.wait(30);
        }
        r.wait(10000);
        r.check(g.story.flags["sta_malak_dead"]&&g.story.numbers["k_end_malak_jedi_used"]==8,
                "Encounter did not finish all phases");
        r.check(r.ended&&r.roll&&r.films>=2&&g.code==(choice==1?"stunt_55a":"stunt_57"),"Ending handoff");
        r.check(g.faults.empty()&&g.missing.empty(),"Unhandled ending command");
        std::cout<<"Isolated ending "<<choice<<" reached credits and EndGame, movies "<<r.films<<"\n"<<std::flush;
    }
}
