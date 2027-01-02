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
        // Return through a different door while a companion is carrying
        // the party. A cached pursuer must not keep the whole area in combat.
        const auto origin=rules.choices.front();
        auto hero=new_character(rules,origin.profession,rules.classes[origin.profession].recommended);
        Campaign g(db,Module{},hero,origin,"Test",look.player(origin.profession,origin.gender));
        g.begin();
        ObjectSpawn actor;actor.hp=actor.max_hp=20;
        const auto ally=g.add(actor),guard=g.add(actor);
        g.story.party.push_back(ally);
        ObjectSpawn door;door.kind=ObjectKind::Waypoint;door.tag="return_here";door.pose.x=30;
        g.add(door);
        const auto home=g.code;
        g.attack(guard,ally);
        g.enter_module(Module{},"other",{});
        g.damage(g.player,1000,0);
        g.enter_module(Module{},home,door.tag);
        require(!g.get(guard)->target&&!g.get(guard)->last_enemy&&!g.get(ally)->last_enemy,
                "Cached pursuit survived distant re-entry");
        for(int i=0;i<21;++i)g.tick(.25f);
        require(!g.get(g.player)->dying&&g.get(g.player)->hp==1,"Distant pursuit prevented party recovery");

        // Re-enter with everyone conscious. The regular guard is still
        // out of range, but another guard is nearby and a scout sees farther.
        g.attack(guard,ally);
        actor.pose.x=10;
        const auto nearby=g.add(actor);
        g.attack(nearby,g.player);
        actor.pose.x=0;actor.perception_range=10;
        const auto scout=g.add(actor);
        g.attack(scout,g.player);
        actor.perception_range=11;
        const auto a=g.add(actor),b=g.add(actor);
        g.attack(a,b);
        g.enter_module(Module{},"other",{});
        g.enter_module(Module{},home,door.tag);
        require(!g.get(guard)->target&&!g.get(guard)->last_enemy,"Distant pursuit persisted with healthy party");
        require(g.get(nearby)->target==g.player&&g.get(scout)->target==g.player&&g.get(g.player)->last_enemy==scout,
                "Local pursuit lost on re-entry");
        require(g.get(a)->target==b&&g.get(b)->target==a,"Unrelated NPC duel interrupted on re-entry");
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
    {
        // Both sides already have each other selected when a hostility
        // script switches a combatant to the neutral faction.
        const auto origin=rules.choices.front();
        auto hero=new_character(rules,origin.profession,rules.classes[origin.profession].recommended);
        Campaign g(db,Module{},hero,origin,"Test",look.player(origin.profession,origin.gender));
        g.begin();
        ObjectSpawn actor;actor.hp=actor.max_hp=100;actor.faction=1;
        auto& enemy=g.entities.at(g.add(actor));
        auto& bystander=g.entities.at(g.add(actor));
        auto& pc=g.entities.at(g.player);
        using V=ncs::Value;
        auto call=[&](std::string_view name,std::vector<V> args) {
            auto id=g.actions.find(name);
            require(id>=0,"Missing campaign test command");
            const auto& meta=g.actions.at(static_cast<std::size_t>(id));
            ncs::Call c;
            c.self=g.player;c.name=meta.name;c.result=meta.result;
            c.id=static_cast<std::uint16_t>(id);c.args=std::move(args);c.supplied=c.args.size();
            return g.dispatch(c);
        };
        const auto previous=g.code;
        g.code="tar_m04aa";
        call("SpeakString",{V::string("Visible message"),V::integer(0)});
        call("SpeakString",{V::string("destroying...TestActor"),V::integer(0)});
        require(g.notification=="Visible message","Undercity cleanup appeared on HUD");
        g.code=previous;
        g.notification.clear();
        g.attack(pc.id,enemy.id);
        bystander.target=pc.id;
        call("ChangeToStandardFaction",{V::obj(enemy.id),V::integer(5)});
        require(!pc.target&&!enemy.target&&bystander.target==pc.id,"Mutual attack survived scripted truce");
        bystander.target=0;
        require(g.can_save()&&!call("GetLastHostileActor",{V::obj(pc.id)}).object&&
                call("GetLastAttacker",{V::obj(pc.id)}).object==enemy.id,"Neutral actor blocked saving or dialogue");
        call("ChangeToStandardFaction",{V::obj(enemy.id),V::integer(1)});
        g.attack(pc.id,enemy.id);
        call("ChangeToStandardFaction",{V::obj(enemy.id),V::integer(1)});
        require(pc.target==enemy.id&&enemy.target==pc.id&&!g.can_save(),"Still-hostile target lost");
        call("AdjustReputation",{V::obj(enemy.id),V::obj(pc.id),V::integer(50)});
        require(g.can_save()&&!pc.target&&!enemy.target,"Reputation change left one side attacking");

        // A reflected bolt must strike the shooter's own shield. Give the
        // defender an overwhelming opposed roll to make this deterministic.
        bystander.active=false;
        call("ChangeToStandardFaction",{V::obj(enemy.id),V::integer(1)});
        enemy.pose=pc.pose;enemy.pose.x+=4;enemy.pose.dir_x=-1;enemy.pose.dir_y=0;
        enemy.feats={55};enemy.cooldown=3;
        g.add_item(pc.id,"g_w_blstrpstl001",1,16);
        g.add_item(enemy.id,"g_w_lghtsbr01",1,16);
        auto apply=[&](Id who,V effect){
            call("ApplyEffectToObject",{V::integer(2),effect,V::obj(who),V::real(0)});
        };
        apply(enemy.id,call("EffectBlasterDeflectionIncrease",{V::integer(100)}));
        for(auto id:{pc.id,enemy.id})apply(id,call("EffectTemporaryHitpoints",{V::integer(40)}));
        require(g.gear.stats(g,enemy).can_deflect&&g.magic.stats(enemy.id).deflection==100,
                "Reflection fixture missing saber training");
        g.attack(pc.id,enemy.id);
        g.tick(.05f);
        require(pc.last_attack_result==9&&g.magic.stats(pc.id).temporary_hp<40&&
                g.magic.stats(enemy.id).temporary_hp==40,"Reflected shot charged the wrong shield");
    }
    {
        // The Sith base transformer has hardness 5. Compare the displayed
        // damage with the HP lost, even on protected and finishing hits.
        auto base=load_module(root,"tar_m09aa",db.get());
        auto transformer=base.find("tar09_transformer");
        require(transformer&&transformer->hardness==5,"Missing Sith base transformer");
        auto origin=rules.choices.front();
        auto hero=new_character(rules,origin.profession,rules.classes[origin.profession].recommended);
        Campaign g(db,Module{},hero,origin,"Tester",look.player(origin.profession,origin.gender));
        g.begin();
        auto& pc=g.entities.at(g.player);
        auto hit=[&](Entity& target){
            target.pose=pc.pose;target.pose.x+=1;target.pose.dir_x=-1; // no sneak dice
            target.cooldown=100;
            const int before=target.hp;
            g.attack(pc.id,target.id);
            for(int i=0;i<20;++i){
                pc.cooldown=0;pc.last_attack_result=0;
                g.tick(.05f);
                if(pc.last_attack_result==4)continue;
                const auto loss=before-target.hp;
                require(g.notification==pc.name+" hit "+target.name+" for "+std::to_string(loss),
                        "Combat notification disagrees with actual HP lost");
                return loss;
            }
            throw std::runtime_error("No hit landed in combat notification test");
        };
        auto& device=g.entities.at(g.add(*transformer));
        pc.abilities[Str]=10;
        require(hit(device)==0&&device.last_damager==pc.id,"Hardness did not absorb an unarmed hit");
        pc.abilities[Str]=22;
        const auto loss=hit(device); // 1d3 + 6 strength - 5 hardness
        require(loss>=2&&loss<=4&&loss==device.last_damage,"Partial hardness mitigation");
        ObjectSpawn door;door.kind=ObjectKind::Door;door.hp=door.max_hp=10;door.locked=door.key_required=true;
        require(hit(g.entities.at(g.add(door)))==0,"Protected door took damage");
        ObjectSpawn actor;actor.hp=actor.max_hp=2;actor.min_one_hp=true;
        auto& foe=g.entities.at(g.add(actor));
        require(hit(foe)==1,"Minimum HP ignored");
        foe.min_one_hp=false;foe.plot=true;
        require(hit(foe)==0&&foe.last_damage==1,"Protected actor lost HP or damage history");
        foe.plot=false;
        require(hit(foe)==1&&foe.dying,"Finishing hit did not use remaining HP");
    }
    {
        // Opening another character's door must not borrow the player's
        // security skill, consume their key, or report the player as opener.
        auto origin=rules.choices.front();
        auto hero=new_character(rules,origin.profession,rules.classes[origin.profession].recommended);
        Campaign g(db,Module{},hero,origin,"Test",look.player(origin.profession,origin.gender));
        g.begin();
        ObjectSpawn npc;npc.hp=npc.max_hp=10;npc.faction=5;
        auto actor=g.add(npc);
        auto key=g.add_item(g.player,"g_i_medeqpmnt01");
        require(g.get(key)&&!g.get(key)->tag.empty(),"Missing key fixture");
        ObjectSpawn gate;gate.kind=ObjectKind::Door;gate.locked=gate.key_required=gate.remove_key=true;
        gate.key_name=g.get(key)->tag;
        auto& door=g.entities.at(g.add(gate));
        using V=ncs::Value;
        auto act=[&](std::string_view name){
            ncs::Call c;c.name=name;c.self=actor;c.id=static_cast<std::uint16_t>(g.actions.find(name));
            c.args={V::obj(door.id)};
            g.dispatch(c);g.tick(.05f);
        };
        act("ActionOpenDoor");
        require(door.locked&&!door.open&&g.get(key)&&g.get(key)->owner==g.player,"NPC borrowed party key");
        g.transfer(key,actor,true);
        act("ActionOpenDoor");
        require(!door.locked&&door.open&&!g.get(key)&&door.last_user==actor,"NPC failed to use own key");
        act("ActionCloseDoor");
        require(!door.open&&door.last_user==actor,"Wrong scripted door closer");
        door.key_name.clear();door.key_required=false;door.open_dc=30;
        g.get(g.player)->skills[6]=30;
        act("ActionLockObject");
        act("ActionUnlockObject");
        require(door.locked,"NPC borrowed party security");
        g.get(actor)->skills[6]=30;
        g.get(g.player)->skills[6]=0;
        act("ActionUnlockObject");
        require(!door.locked&&door.last_user==actor&&g.faults.empty(),"NPC security skill ignored");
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
