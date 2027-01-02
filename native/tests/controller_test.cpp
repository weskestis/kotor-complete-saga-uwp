// SPDX-License-Identifier: GPL-3.0-or-later
// Private PC-data integration test. No script injection, quest writes, actor
// teleports or unlocked-door overrides. Replays gamepad events on the live host.
#include "control.hpp"
#include "chargen.hpp"
#include "picture.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
void need(bool ok,const char* report){if(!ok)throw std::runtime_error(report);}
}
void test_bitmaps(){
    using namespace k1;
    MenuRepeat repeat;
    need(!repeat.update(2,.01f),"No repeat on new press");
    for(int i=0;i<38;++i)need(!repeat.update(2,.01f),"Scroll delay");
    int repeats=0;
    for(int i=0;i<240;++i)repeats+=repeat.update(2,.01f)==2;
    need(repeats>=27&&repeats<=31,"Scrolling rate");
    need(!repeat.update(4,.05f)&&!repeat.update(0,.05f)&&!repeat.update(4,.05f),"Scroll release");
    Texture t;t.width=1;t.height=2;t.pixels={255,0,0,128,0,0,255,255};
    need(bitmap_pixels(t)==std::vector<std::uint8_t>({255,0,0,255,0,0,128,128}),"UI RGBA conversion");
    t.format=PixelFormat::BC1;t.pixels={0,0,255,255,3,1,0,0};
    need(bitmap_pixels(t)==std::vector<std::uint8_t>({255,255,255,255,0,0,0,0}),"BC1 alpha");
    t.format=PixelFormat::BC3;t.pixels={128,0,0,0,0,0,0,0,0,248,0,0,0,0,0,0};
    auto pixels=bitmap_pixels(t);
    need(pixels[2]==128&&pixels[3]==128,"BC3 alpha");
}
void test_controller_pc(const std::filesystem::path& root){
    using namespace k1;
    auto s=load_session(root);
    Chargen hero(*s.database,s.rules);
    hero.set_name("Tester");
    s.hero=hero.hero;s.choice=hero.choice;
    TextureSource art(*s.database,true);
    need(!bitmap_pixels(art.find(hero.portrait_ref())).empty(),"Player portrait");
    need(!bitmap_pixels(art.find("load_end_m01aa")).empty(),"Title bitmap");
    s.start("Tester",hero.appearance(),[&](Entity& entity){hero.apply(entity);});
    auto& g=*s.game;
    Control pad(s);
    g.interface_command=[&](const ncs::Call& call){
        if(pad.handle(call))return true;
        return call.name=="DoSinglePlayerAutoSave"||call.name=="ShowTutorialWindow"||
               call.name=="RevealMap"||call.name=="SetDialogPlaceableCamera"||
               call.name.substr(0,5)=="Music"||call.name.substr(0,7)=="Ambient";
    };
    g.flush_interface();
    const auto instructor=g.find("end_trask");
    bool entering=false,arrived=false;
    auto frame=[&](Buttons b={}){
        if(!g.movies.empty())g.movies.pop_front();
        else pad.step(b,.05f);
        if(g.talk.cursor.active&&g.talk.data.resref=="end_trask01"&&!arrived){
            if(g.talk.paused)entering=true;
            else if(entering){
                const auto& npc=g.entities.at(instructor).pose;
                const auto& pc=g.entities.at(g.main_pc()).pose;
                need(std::hypot(npc.x-pc.x,npc.y-pc.y)<1.1f,"Dialogue resumed outside the cabin");
                arrived=true;
            }
        }
    };
    auto wait=[&](int count) {
        for(int i=0;i<count;++i){
            Buttons b;
            b.menu=pad.panel==Panel::Roster||pad.panel==Panel::Tutorial;
            b.a=g.talk.cursor.active&&!g.talk.paused&&pad.elapsed>1;
            frame(b);
        }
    };
    auto look=[&](Id id) {
        auto e=g.get(id);need(e,"Missing target");
        auto& p=g.entities.at(g.leader).pose;
        float delta=std::atan2(e->pose.x-p.x,e->pose.y-p.y)-pad.yaw;
        delta=std::atan2(std::sin(delta),std::cos(delta));
        for(unsigned i=0;i<26&&std::abs(delta)>.001f;++i){
            Buttons b;b.yaw=std::clamp(delta/.1375f,-1.f,1.f);frame(b);
            delta-=b.yaw*.1375f;
        }
        for(int j=0;j<20&&pad.target!=id;++j){Buttons b;b.rb=true;frame(b);}
    };
    auto walk=[&](int count){Buttons b;b.forward=1;for(int i=0;i<count;++i)frame(b);};
    auto press=[&](bool Buttons::*key){Buttons b;b.*key=true;frame(b);};
    wait(520);
    need(arrived,"Opening speaker never reached the player");
    need(!g.busy()&&g.story.numbers.at("end_trasktalk")==1,"Opening input");
    auto locker=g.find("end_locker01"),door=g.find("end_door01");
    look(locker);walk(12);press(&Buttons::a);
    need(pad.panel==Panel::Container&&pad.list.size()>=4,"Loot interaction");
    press(&Buttons::y);press(&Buttons::y);
    need(pad.panel==Panel::Inventory,"Open inventory");
    // A failed bumper equip on a medpac must not persist after the next
    // successful equip, even if both happen within the toast timeout.
    for(std::size_t i=0;i<pad.list.size()&&
        g.get(pad.list.at(pad.row))->resref!="g_i_medeqpmnt01";++i)press(&Buttons::down);
    press(&Buttons::rb);
    need(pad.toast=="Cannot equip this item"&&pad.timeout>0,"Non-equipment warning");
    for(auto slot:{2u,16u}){
        for(std::size_t i=0;i<pad.list.size();++i){
            auto item=g.get(pad.list.at(pad.row));
            if(item&&g.gear.slot(g.entities.at(g.player),*item)==slot){press(&Buttons::a);break;}
            press(&Buttons::down);
        }
        bool equipped=false;
        for(auto id:pad.list)if(g.entities.at(id).equipped==slot)equipped=true;
        need(equipped,"Equip from locker");
        need(pad.toast!="Cannot equip this item"||!pad.timeout,"Stale equipment warning");
    }
    press(&Buttons::b);wait(450);
    need(g.story.party.size()==2,"Companion did not join");
    press(&Buttons::right);
    need(g.leader!=g.player,"Switch to companion");
    look(door);walk(31);press(&Buttons::a);wait(200);
    need(g.entities.at(door).open&&g.leader==g.player,"Scripted door did not open");
    look(door);walk(53);wait(250);
    need(g.entities.at(g.leader).pose.x>21.2f,"Cannot walk through opened door");
    need(!g.busy()&&!g.faults.size()&&g.missing.empty(),"Conversation after door");
    auto stack=g.add_item(g.player,"g_i_medeqpmnt01",3);
    need(stack&&g.get(stack)->item.stack>=3,"Supply stack");
    auto count=g.get(stack)->item.stack;
    g.loot=locker;pad.open(Panel::Container);
    press(&Buttons::rb);
    need(pad.depositing,"Container deposit mode");
    auto slot=std::find(pad.list.begin(),pad.list.end(),stack);
    need(slot!=pad.list.end(),"Supply missing from deposit menu");
    for(std::size_t i=0;i<static_cast<std::size_t>(slot-pad.list.begin());++i)press(&Buttons::down);
    press(&Buttons::a);
    need(g.get(stack)&&g.get(stack)->item.stack==count-1,"Deposit split");
    press(&Buttons::lb);press(&Buttons::y);
    need(g.get(stack)&&g.get(stack)->item.stack==count,"Take stack back");
    // Isolate queue mechanics after the unmodified controller replay.
    auto pc=g.get(g.player);
    ObjectSpawn training;training.kind=ObjectKind::Creature;
    training.hp=training.max_hp=100;training.pose=pc->pose;training.pose.x+=1;
    {
        // Keep a nearby defeated actor out of the bumper cycle if all
        // remaining equipment is hidden. Plot drops must still be usable.
        const auto fallen=g.add(training);
        auto& body=g.entities.at(fallen);
        body.pose=pc->pose;body.dying=true;body.hp=0;
        const auto item=g.add_item(fallen,"g_i_medeqpmnt01");
        auto& contents=g.entities.at(item);
        contents.drop=false;contents.item.plot=false;
        for(unsigned n=0;n<12;++n){
            press(&Buttons::rb);
            need(pad.target!=fallen,"Hidden corpse loot took target focus");
        }
        contents.item.plot=true;
        for(unsigned n=0;n<12&&pad.target!=fallen;++n)press(&Buttons::rb);
        need(pad.target==fallen,"Mission loot missing from target cycle");
        press(&Buttons::a);
        need(pad.panel==Panel::Container&&g.loot==fallen&&pad.list==std::vector<Id>{item},
             "Selected loot and inventory list disagree");
        press(&Buttons::b);
        g.remove(fallen);
    }
    auto dummy=g.add(training);
    g.get(dummy)->reputation[pc->faction]=0;
    pad.target=dummy;
    pad.show_actions();
    for(int n=0;n<5;++n)press(&Buttons::x);
    need(pad.plan().size()==4&&pad.paused(),"Round queue capacity");
    press(&Buttons::view);press(&Buttons::b);
    need(!pad.paused()&&pad.plan().size()==3,"Round queue undo");
    pc->cooldown=1;pad.process_orders(.05f);
    need(pad.plan().size()==3,"Round cooldown");
    pc->cooldown=0;pad.process_orders(.05f);
    need(pc->target==dummy&&pad.plan().size()==2,"Queued attack");
    ncs::Call user;user.self=pc->id;user.name="GetUserActionsPending";
    user.id=static_cast<std::uint16_t>(g.actions.find(user.name));
    user.result=ncs::Kind::Int;
    need(g.dispatch(user).i,"Controller queue was invisible to combat scripts");
    press(&Buttons::b);need(pad.plan().empty(),"Cancel orders");
    need(!g.dispatch(user).i,"Canceled orders still pending");
    ncs::Call run;run.name="ActionMoveToObject";run.self=dummy;
    run.id=static_cast<std::uint16_t>(g.actions.find(run.name));
    run.args={ncs::Value::obj(pc->id),ncs::Value::integer(1),ncs::Value::real(1.f)};
    g.dispatch(run);
    user.self=dummy;
    need(!g.dispatch(user).i,"NPC pursuit mistaken for player orders");
    ObjectSpawn device;device.kind=ObjectKind::Placeable;device.usable=false;
    device.max_hp=device.hp=100;device.on_death="test";device.pose=pc->pose;device.pose.y+=1;
    auto fixture=g.add(device);
    auto& unit=g.entities.at(fixture);
    need(Control::destructible(unit),"Destructible scene target");
    unit.plot=true;need(!Control::destructible(unit),"Protect plot objects");
    unit.plot=false;pc->cooldown=3;
    look(fixture);need(pad.target==fixture,"Focus non-usable device");
    press(&Buttons::x);need(pc->target==fixture,"Weapon attack on device");
    press(&Buttons::b);
    unit.locked=true;unit.open_dc=85;unit.has_inventory=true;unit.is_static=false;
    pc->cooldown=3;
    look(fixture);press(&Buttons::x);
    need(pad.failed_lock==fixture&&!pc->target,"Offer bash only after failed security");
    press(&Buttons::b);need(!pad.failed_lock,"Cancel bash prompt");
    press(&Buttons::x);press(&Buttons::x);
    need(pc->target==fixture&&!pad.failed_lock,"Confirm weapon attack on lock");
    press(&Buttons::b);
    unit.kind=ObjectKind::Door;unit.open=true;unit.open_dc=0;
    look(fixture);need(pad.target==fixture,"Open gate target");
    press(&Buttons::x);
    need(unit.open&&unit.locked&&!pad.failed_lock&&!pc->target,"Do not pick a script-opened gate");
    unit.kind=ObjectKind::Placeable;unit.open=false;unit.locked=false;
    pad.open(Panel::Party);
    need(pad.sheet.title=="Attributes"&&pad.sheet.body.find("Dexterity")!=std::string::npos,"Party attributes");
    const auto before_rng=g.rng;
    press(&Buttons::rb);
    need(pad.sheet.title=="Combat"&&pad.sheet.body.find("Defense")!=std::string::npos,"Party combat");
    press(&Buttons::rb);
    need(pad.sheet.title=="Skills"&&pad.sheet.body.find(g.rules.skills[0].name)!=std::string::npos,"Party skills");
    press(&Buttons::rb);need(pad.sheet.title=="Feats"&&!pad.sheet.body.empty(),"Party feats");
    press(&Buttons::rb);need(pad.sheet.title=="Force powers"&&!pad.sheet.body.empty(),"Party powers");
    press(&Buttons::rb);need(pad.sheet.page==0,"Wrap party pages");
    press(&Buttons::lb);need(pad.sheet.page==4&&g.rng==before_rng,"Read-only character sheet");
    press(&Buttons::b);
    // A cutscene actor can be replaced with a stored copy of the same companion.
    ncs::Call roster;roster.name="ShowPartySelectionGUI";
    roster.args={ncs::Value::string(""),ncs::Value::integer(42),ncs::Value::integer(-1)};
    auto staged=g.add(training);
    g.story.available[42]=staged;g.story.selectable[42]=false;
    need(pad.handle(roster)&&pad.forced==std::vector<Id>{staged},"Opening roster slot");
    auto stored=g.add(training);
    g.get(staged)->removed=true;g.get(stored)->active=false;g.story.available[42]=stored;
    pad.refresh_list();
    need(pad.forced==std::vector<Id>{stored}&&
         std::find(pad.list.begin(),pad.list.end(),stored)!=pad.list.end(),"Replaced roster slot");
    press(&Buttons::menu);
    need(g.party_member(stored)&&g.get(stored)->active&&!g.party_member(staged),"Confirm required slot");
    // A companion ordered to stay with the leader should keep following
    // when another combatant takes a shot, even after an earlier fight.
    auto opponent=g.add(training);
    auto& ally=g.entities.at(stored);
    g.party_ai=0;
    g.attack(opponent,stored);
    need(ally.target==opponent,"Normal retaliation");
    g.entities.at(opponent).target=0;
    pad.show_actions();
    press(&Buttons::left);
    need(g.party_ai==2&&!ally.target,"Switching to Passive did not break pursuit");
    g.attack(opponent,stored);
    need(!ally.target&&ally.last_enemy==opponent,"Passive companion started a pursuit");
    g.attack(stored,opponent);
    need(ally.target==opponent,"Passive suppressed an explicit order");
    press(&Buttons::right);
    need(!g.party_ai,"Restore attack mode");
    // Isolate the pending travel step using the Hawk's original boarding
    // waypoint. Walking backward across the departure trigger must not also
    // walk the player off the ship after the camera turns around.
    pad.open(Panel::Play);
    g.transition={"ebo_m12aa","K_EBN_RAMP_ENTRANCE",{}};
    Buttons held;
    held.forward=-1;
    for(int j=0;j<16;++j)frame(held);
    const auto ramp=g.get(g.find("K_EBN_RAMP_ENTRANCE"));
    need(g.code=="ebo_m12aa"&&ramp&&pad.panel==Panel::Play,"Held stick reactivated the ship exit");
    const auto& aboard=g.entities.at(g.leader).pose;
    need(std::hypot(aboard.x-ramp->pose.x,aboard.y-ramp->pose.y)<.1f,"Moved on arrival with stick held");
    const auto bearing=pad.yaw;
    held.forward=0;held.side=1;held.yaw=1;
    frame(held);
    need(pad.yaw!=bearing&&std::hypot(aboard.x-ramp->pose.x,aboard.y-ramp->pose.y)<.1f,
         "Stick guard blocked the camera or released on a change of direction");
    frame();
    walk(3);
    need(std::hypot(aboard.x-ramp->pose.x,aboard.y-ramp->pose.y)>.4f,"Movement did not resume at neutral");
    std::cout<<"Controller replay passed through character creation, locker, equipment, party, first door and corridor.\n";
}
