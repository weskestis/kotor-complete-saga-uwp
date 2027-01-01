// SPDX-License-Identifier: GPL-3.0-or-later
#include "campaign.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace {
void expect_effect(bool ok,const char* what){if(!ok)throw std::runtime_error(what);}
}

void test_effects_pc(const std::filesystem::path& root) {
    using namespace k1;
    using V=ncs::Value;
    auto db=std::make_shared<Resources>(root);
    auto rules=load_rules(*db);
    auto origin=rules.choices.front();
    auto actor=new_character(rules,origin.profession,rules.classes[origin.profession].recommended);
    Campaign g(db,Module{},actor,origin,"Test",130);
    auto& pc=g.entities.at(Campaign::player);
    pc.force=pc.max_force=500;
    pc.hp=pc.max_hp=100;
    pc.classes={{3,18,{17}}};
    g.begin();
    const auto subject=V::obj(pc.id);
    auto cmd=[&](std::string_view name,std::vector<V> args,Id self=Campaign::player) {
        auto id=g.actions.find(name);
        expect_effect(id>=0,"Missing effect command");
        const auto& meta=g.actions.at(static_cast<std::size_t>(id));
        expect_effect(args.size()==meta.args.size(),"Wrong effect test argument count");
        ncs::Call c;
        c.id=static_cast<std::uint16_t>(id);c.self=self;c.name=meta.name;c.result=meta.result;
        c.args=std::move(args);c.supplied=c.args.size();
        auto result=g.dispatch(c);
        expect_effect(result.kind==c.result,"Wrong effect command return type");
        return result;
    };
    auto i=V::integer;auto f=V::real;
    auto apply=[&](V effect,int mode,float seconds=0.f){
        cmd("ApplyEffectToObject",{i(mode),effect,subject,f(seconds)});
    };
    auto first=[&](){return cmd("GetFirstEffect",{subject});};
    auto next=[&](){return cmd("GetNextEffect",{subject});};
    auto defense=cmd("EffectACIncrease",{i(4),i(0),i(8199)});
    auto power=cmd("EffectAbilityIncrease",{i(0),i(2)});
    auto link=cmd("EffectLinkEffects",{defense,power});
    auto magical=cmd("SupernaturalEffect",{link});
    auto strength=cmd("GetAbilityScore",{subject,i(0)}).i;
    apply(magical,1,3);
    expect_effect(g.magic.count(pc.id)==2 && g.magic.stats(pc.id).armor==4 &&
                  cmd("GetAbilityScore",{subject,i(0)}).i==strength+2,"Linked modifiers");
    auto active=first();auto other=next();
    expect_effect(cmd("GetIsEffectValid",{active}).i && cmd("GetIsEffectValid",{other}).i &&
                  !cmd("GetIsEffectValid",{next()}).i,"Effect walk");
    expect_effect(cmd("GetEffectCreator",{active}).object==pc.id &&
                  cmd("GetEffectSubType",{active}).i==16 && cmd("GetEffectDurationType",{active}).i==1,
                  "Applied effect metadata");
    cmd("RemoveEffect",{subject,other});
    expect_effect(g.magic.count(pc.id)==0 && !cmd("GetIsEffectValid",{active}).i,"Linked removal");
    apply(magical,1,3);
    g.magic.tick(g,1);
    auto snapshot=g.magic.serialize();
    g.magic.tick(g,2.1f);
    expect_effect(!g.magic.count(pc.id),"Timed expiry");
    g.magic.deserialize(snapshot,g.actions);
    expect_effect(g.magic.serialize()==snapshot && g.magic.count(pc.id)==2,"Effects round trip");
    auto broken=snapshot;broken.pop_back();
    try{g.magic.deserialize(broken,g.actions);throw std::runtime_error("Truncated effect save was accepted");}
    catch(const ncs::Error&){}
    expect_effect(g.magic.serialize()==snapshot,"Transactional restore");
    g.magic.tick(g,2.1f);
    expect_effect(!g.magic.count(pc.id),"Restored timer");
    apply(cmd("EffectTemporaryHitpoints",{i(9)}),2);
    expect_effect(g.magic.absorb(pc.id,4)==0 && g.magic.stats(pc.id).temporary_hp==5,"Temporary HP consumption");
    expect_effect(g.magic.absorb(pc.id,10)==5 && !g.magic.count(pc.id),"Temporary HP exhaustion");
    apply(cmd("EffectDamageResistance",{i(256),i(5),i(6)}),2);
    expect_effect(g.magic.absorb(pc.id,7,2)==7 && g.magic.absorb(pc.id,7,256)==2 &&
                  g.magic.absorb(pc.id,7,256)==6 && !g.magic.count(pc.id),"Typed resistance and limits");
    apply(cmd("EffectDamage",{i(20),i(8),i(0)}),0);
    expect_effect(pc.hp==80,"Instant damage");
    apply(cmd("EffectHeal",{i(5)}),0);
    apply(cmd("EffectRegenerate",{i(2),f(.5f)}),1,2);
    g.magic.tick(g,5);
    expect_effect(pc.hp==93 && !g.magic.count(pc.id),"Bounded regeneration");
    apply(cmd("EffectImmunity",{i(12)}),2);
    auto stun=cmd("EffectStunned",{});
    expect_effect(cmd("GetIsLinkImmune",{subject,stun}).i==1,"Stun immunity");
    apply(stun,1,2);
    expect_effect(!g.magic.stats(pc.id).disabled,"Immune actor disabled");
    cmd("ClearAllEffects",{});
    apply(stun,1,2);
    expect_effect(g.magic.stats(pc.id).disabled,"Missing control effect");
    g.magic.tick(g,2);
    expect_effect(!g.magic.stats(pc.id).disabled,"Expired control effect");
    auto talent=cmd("TalentSpell",{i(17)});
    expect_effect(cmd("GetCreatureHasTalent",{talent,subject}).i && cmd("GetIdFromTalent",{talent}).i==17 &&
                  cmd("GetTypeFromTalent",{talent}).i==0,"Force talent");
    // Execute a genuine global impact script using the installed power table.
    expect_effect(g.magic.cast(g,pc.id,pc.id,17),"Could not cast known power");
    snapshot=g.magic.serialize();
    g.magic.deserialize(snapshot,g.actions);
    for(int j=0;j<10;++j)g.tick(.1f);
    expect_effect(g.faults.empty() && g.magic.stats(pc.id).armor>0 && pc.force<pc.max_force &&
                  cmd("GetHasSpellEffect",{i(17),subject}).i && cmd("GetLastSpell",{}).i==17,
                  "Delayed Force armor script or status provenance");
    g.magic.tick(g,60);
    expect_effect(g.magic.stats(pc.id).armor==0,"Force armor failed to expire");
    // Schedule a known AI talent right after attacking. The attack and
    // spell must share one round timer.
    pc.force=pc.max_force;
    const auto fp=pc.force;
    pc.cooldown=3.f;
    cmd("ActionUseTalentOnObject",{talent,subject});
    for(int j=0;j<25;++j)g.tick(.1f);
    expect_effect(pc.force==fp,"A combat talent fired during weapon recovery");
    for(int j=0;j<8;++j)g.tick(.1f);
    expect_effect(pc.force<fp&&pc.cooldown>2.f,"Queued talent missed its next round");
    // k_inc_generic requests 0x1408 for healing, even on enemies with
    // powerful attack feats. Each F digit is an independent wildcard.
    ObjectSpawn foe;
    foe.kind=ObjectKind::Creature;
    foe.race=6;
    foe.feats={83,82};
    foe.hp=10;foe.max_hp=70;
    foe.abilities.fill(10);
    auto id=g.add(foe);
    auto npc=V::obj(id);
    auto choose=[&](int category){
        return cmd("GetCreatureTalentBest",{i(category),i(20),npc,i(0),i(-1),i(-1)});
    };
    expect_effect(!cmd("GetIsTalentValid",{choose(0x1408)}).i &&
                  cmd("GetIdFromTalent",{choose(0x1104)}).i==83 &&
                  cmd("GetIdFromTalent",{choose(0x1111)}).i==82 &&
                  cmd("GetIdFromTalent",{choose(0xfff4)}).i==83,
                  "Distinct melee, ranged and healing talent categories");
    for(int j=0;j<10;++j){
        auto t=cmd("GetCreatureTalentRandom",{i(0xf8ff),subject,i(0)});
        expect_effect(cmd("GetIdFromTalent",{t}).i==17,"Force buff wildcard category");
    }
    auto pack=g.add_item(id,"g_i_medeqpmnt01");
    auto med=choose(0x1408);
    expect_effect(pack && cmd("GetIdFromTalent",{med}).i==64 &&
                  cmd("GetCreatureHasTalent",{med,npc}).i,"Medpac talent selection");
    cmd("ActionUseTalentOnObject",{med,npc},id);
    for(int j=0;j<15;++j)g.tick(.1f);
    expect_effect(g.get(id)->hp>10 && !g.get(pack) && !cmd("GetCreatureHasTalent",{med,npc}).i &&
                  !cmd("GetIsTalentValid",{choose(0x1408)}).i,"Medpac action spent once");

    // k_ai_master may select Lightning at the start of a long chase.
    // The target can move, or a door can close, before the action runs.
    auto lightning=cmd("TalentSpell",{i(35)});
    auto wave=cmd("TalentSpell",{i(26)});
    auto& caster=*g.get(id);
    caster.pose=pc.pose;
    caster.pose.x+=12;
    caster.classes={{3,18,{35}}};
    caster.force=caster.max_force=500;
    caster.cooldown=0;
    expect_effect(g.magic.talent_in_range(g,lightning.object,caster.pose,pc.pose)&&
                  !g.magic.talent_in_range(g,wave.object,caster.pose,pc.pose),"Short and medium Force ranges");
    int casts=0;
    g.magic.casting=[&](Id source,Id target,int spell,const Pose&){
        if(source==id&&target==pc.id&&spell==35)++casts;
    };
    g.line_of_sight=[](const Pose&,const Pose&){return false;};
    cmd("ActionUseTalentOnObject",{lightning,subject},id);
    for(int j=0;j<66;++j)g.tick(.1f);
    expect_effect(!casts && caster.force==500,"Lightning passed through a closed door");
    g.line_of_sight={};
    caster.pose.x=pc.pose.x+19;
    cmd("ActionUseTalentOnObject",{lightning,subject},id);
    g.tick(.1f);
    expect_effect(!casts && caster.force==500 && caster.pose.x<pc.pose.x+19,"Ranged caster did not approach");
    for(int j=0;j<20 && !casts;++j)g.tick(.1f);
    expect_effect(casts==1 && caster.force<500 && caster.pose.x<=pc.pose.x+15,
                  "Caster failed to use Lightning within the table range");
}

