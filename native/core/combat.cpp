// SPDX-License-Identifier: GPL-3.0-or-later
#include "campaign.hpp"
#include <algorithm>
#include <cmath>

namespace k1 {
void Campaign::damage(Id victim,int amount,Id by,int type) {
    auto target=get(victim);
    if(!target||target->dying||amount<=0)return;
    target->last_enemy=by;
    if(target->plot&&target->kind!=ObjectKind::Creature)return;
    const int before=target->hp;
    const auto floor=target->min_one_hp?1:0;
    target->hp=std::max(floor,target->hp-std::max(0,amount-target->hardness));
    target->last_damage_type=type;target->last_damager=by;target->last_damage=before-target->hp;
    bool dead=target->hp<=0;
    if(dead){target->dying=true;target->killed_by=by;target->target=0;}
    run(target->on_damaged,victim,{by});
    if(!dead||target->hp>0||target->removed)return;
    if(party_member(by)&&!party_member(victim))
        if(auto pc=get(player))growth.grant_xp(*this,growth.kill_xp(*pc,*target));
    queues[victim].clear();
    target->animation=-2;target->anim_time=2;
    run(target->on_death,victim,{by});
    if(victim==player)run(module.on_player_death,module_id,{victim});
    if(victim==leader)for(auto id:story.party)if(get(id)&&!get(id)->dying){leader=id;break;}
    for(auto& [id,e]:entities)if(e.target==victim)e.target=0;
}
void Campaign::attack(Id source,Id target) {
    auto a=get(source),b=get(target);
    if(!a||!b||a==b||a->dying||b->dying||!a->active||!b->active)return;
    if(a->target==target)return;
    a->target=target;a->last_enemy=target;b->last_enemy=source;
    if(!b->target&&b->kind==ObjectKind::Creature)b->target=source;
    run(b->on_attacked,target,{source});
}
void Campaign::tick_combat(float dt) {
    auto roll=[&](int sides){return std::uniform_int_distribution<int>(1,std::max(1,sides))(rng);};
    auto mod=[](int score){return ability_mod(static_cast<Byte>(std::clamp(score,0,255)));};
    // A scripted conversation may pause until a nearby fight resolves.
    // Only opposing NPCs already in the same engagement can continue then.
    const bool staged=talk.cursor.active&&talk.paused;
    auto limit=next_id;
    for(auto& [id,e]:entities) {
        if(id>=limit||!movies.empty()||!transition.module.empty()||
           (talk.cursor.active&&!talk.paused)||staged!=talk.cursor.active)break;
        if(e.removed||e.kind!=ObjectKind::Creature||!e.active||e.dying)continue;
        if(staged){
            if(party_member(id))continue;
            auto foe=get(e.target?e.target:e.last_enemy);
            if(!foe||foe->dying||!foe->active||party_member(foe->id)||
               (foe->target!=id&&foe->last_enemy!=id)||reputation(&e,foe)>10)continue;
            auto& p=entities.at(leader).pose;
            if(std::hypot(p.x-e.pose.x,p.y-e.pose.y)>24||(!e.target&&
               std::hypot(foe->pose.x-e.pose.x,foe->pose.y-e.pose.y)>3.f))continue;
            if(!e.target&&e.min_one_hp==foe->min_one_hp)continue;
            e.target=foe->id;
        }
        e.anim_time=std::max(0.f,e.anim_time-dt);
        e.cooldown=std::max(0.f,e.cooldown-dt);
        if(!e.target)continue;
        auto t=get(e.target);
        if(!t||t->dying||!t->active){e.target=0;continue;}
        if(e.cooldown>0)continue;
        const auto buff=magic.stats(e.id),protection=magic.stats(t->id);
        if(buff.disabled)continue;
        const auto w=gear.stats(*this,e);
        float dx=t->pose.x-e.pose.x,dy=t->pose.y-e.pose.y;
        auto distance=std::hypot(dx,dy);
        if(distance>.001f){e.pose.dir_x=dx/distance;e.pose.dir_y=dy/distance;}
        bool in_sight=!line_of_sight||distance<=1.8f||line_of_sight(e.pose,t->pose);
        if(distance>std::max(1.8f,w.main.range)||!in_sight) {
            if(!buff.rooted) {
                const float step=std::min(3.4f*dt*buff.speed,distance-.5f);
                advance(e,t->pose,step);
            }
            continue;
        }
        e.cooldown=3;e.anim_time=1.4f;e.animation=-3;
        const auto defense=gear.stats(*this,*t);
        int dex=mod(t->abilities[Dex]+defense.abilities[Dex]+protection.abilities[Dex]);
        if(defense.dex_cap>=0)dex=std::min(dex,defense.dex_cap);
        const int ac=10+t->natural_ac+defense.armor+protection.armor+dex;
        int base=0;
        for(const auto& cls:e.classes)
            if(cls.id>=0&&static_cast<std::size_t>(cls.id)<rules.classes.size()&&cls.level>0)
                base+=rules.classes[cls.id].bonuses(static_cast<unsigned>(cls.level)).attack;
        auto strike=[&](const WeaponStats& weapon,bool offhand) {
            if(!get(t->id)||t->dying)return;
            const int str=mod(e.abilities[Str]+w.abilities[Str]+buff.abilities[Str]);
            const int bonus=base+buff.attack+weapon.attack+(weapon.ranged?mod(e.abilities[Dex]+w.abilities[Dex]+buff.abilities[Dex]):str);
            int d20=roll(20);
            bool hit=(buff.assured_hit||d20==20||(d20>1&&d20+bonus>=ac))&&!protection.assured_deflection;
            if(hit&&std::max(protection.concealment,buff.miss_chance)>0)
                hit=roll(100)>std::max(protection.concealment,buff.miss_chance);
            e.last_attack_action=3;
            e.last_attack_result=hit?(buff.assured_hit?3:1):(protection.assured_deflection?9:4);
            if(!hit){
                if(attack_event)attack_event(id,t->id,e.last_attack_result,weapon.ranged,offhand);
                if(party_member(id))notification=e.name+" missed";
                return;
            }
            int amount=weapon.flat+buff.damage;
            for(int i=0;i<weapon.dice;++i)amount+=roll(weapon.die);
            if(!weapon.ranged)amount+=offhand?str/2:str;
            if(d20>=weapon.critical && roll(20)+bonus>=ac){amount*=weapon.multiplier;e.last_attack_result=2;}
            for(auto& [num,sides]:weapon.bonus_dice)for(int i=0;i<num;++i)amount+=roll(sides);
            amount=magic.absorb(t->id,std::max(1,amount));
            if(party_member(id)||party_member(t->id))
                notification=e.name+" hit "+t->name+" for "+std::to_string(amount);
            if(attack_event)attack_event(id,t->id,e.last_attack_result,weapon.ranged,offhand);
            damage(t->id,amount,id);
        };
        strike(w.main,false);
        for(int extra=0;extra<std::min(5,buff.attacks);++extra)strike(w.main,false);
        if(w.dual)strike(w.off,true);
        run(e.on_end_round,id,{t->id});
    }
}
}
