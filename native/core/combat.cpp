// SPDX-License-Identifier: GPL-3.0-or-later
#include "campaign.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace k1 {
namespace {
bool locked_object(const Entity& target) {
    return target.locked&&(target.kind==ObjectKind::Door||target.kind==ObjectKind::Placeable);
}
// Preview the same HP change for the HUD before damage scripts run. An
// ignored hit skips OnDamaged, while a hit absorbed by hardness still fires it.
std::optional<int> hp_after_hit(const Campaign& game,const Entity& target,int amount) {
    if(amount<=0||target.plot||(locked_object(target)&&!game.bashable(target.id)))return std::nullopt;
    return std::max(target.min_one_hp?1:0,target.hp-std::max(0,amount-target.hardness));
}
}
int Campaign::adjusted_damage(Id victim,int amount) const {
    if(amount<=0)return 0;
    if(!party_member(victim))return amount;
    // difficultyopt.2da uses 0.5, 1.0 and 1.5 after damage mitigation.
    const auto result=static_cast<long long>(amount)*(std::clamp(difficulty,0,2)+1)/2;
    return static_cast<int>(std::min<long long>(result,std::numeric_limits<int>::max()));
}
int Campaign::base_attack(const Entity& actor) const {
    int total=0;
    for(const auto& cls:actor.classes)
        if(cls.id>=0&&static_cast<std::size_t>(cls.id)<rules.classes.size()&&cls.level>0)
            total+=rules.classes[cls.id].bonuses(static_cast<unsigned>(cls.level)).attack;
    return total;
}
bool Campaign::bashable(Id id) const {
    const auto e=get(id);
    if(!e||!e->locked||e->open||e->dying||!e->active||e->is_static||
       e->hp<=0||e->plot||e->min_one_hp||e->key_required||!e->key_name.empty())return false;
    // The PC modules also use DC 100 to seal script-controlled airlocks
    // and area gates that have no explicit key or Plot flag.
    return e->open_dc<100 && (e->kind==ObjectKind::Door||
           (e->kind==ObjectKind::Placeable&&(e->has_inventory||!e->on_death.empty())));
}
bool Campaign::bash(Id id) {
    if(!bashable(id)||busy()||now<input_after)return false;
    auto actor=get(leader),lock=get(id);
    if(!actor||!actor->active||actor->dying||!actor->commandable)return false;
    auto gear_stats=gear.stats(*this,*actor,lock);
    auto effects=magic.stats(leader);
    if(effects.disabled)return false;
    int strength=ability_mod(static_cast<Byte>(std::clamp(
        actor->abilities[Str]+gear_stats.abilities[Str]+effects.abilities[Str],0,255)));
    auto can_damage=[&](const WeaponStats& w,bool offhand) {
        if(w.no_damage)return false;
        int bonus=w.ranged?std::min(0,strength):offhand&&strength>0?strength/2:strength;
        // Objects have no critical weak spots. Use the same dice and
        // hardness as an ordinary strike and avoid an endless failed attack.
        return std::max(1,w.max_damage+bonus+effects.damage)>lock->hardness;
    };
    if(!can_damage(gear_stats.main,false)&&!(gear_stats.dual&&can_damage(gear_stats.off,true)))
        return false;
    attack(leader,id);
    return actor->target==id;
}
void Campaign::damage(Id victim,int amount,Id by,int type) {
    auto target=get(victim);
    if(!target||target->dying||amount<=0)return;
    target->last_enemy=by;
    const auto after=hp_after_hit(*this,*target,amount);
    if(!after)return;
    const bool lock=locked_object(*target);
    const int before=target->hp;
    target->hp=*after;
    target->last_damage_type=type;target->last_damager=by;target->last_damage=before-target->hp;
    bool dead=target->hp<=0;
    if(dead){target->dying=true;target->killed_by=by;target->target=0;}
    run(target->on_damaged,victim,{by});
    if(!dead||target->hp>0||target->removed)return;
    if(party_member(by)&&!party_member(victim)&&target->kind==ObjectKind::Creature)
        if(auto pc=get(main_pc()))growth.grant_xp(*this,growth.kill_xp(*pc,*target));
    queues[victim].clear();
    target->animation=-2;target->anim_time=2;target->animation_start=now;target->animation_loop=false;
    if(party_member(victim)){
        // Party members with zero VP are incapacitated. Running the ordinary
        // death handlers here can remove a recruit and drop their inventory.
        peaceful=0;
        if(victim==leader)for(auto id:story.party)
            if(auto ally=get(id);ally&&ally->active&&!ally->dying){leader=id;break;}
        if(victim==main_pc()&&!module.on_player_death.empty()&&
           (module.on_player_death!="nw_o0_death"||module.has(module.on_player_death,2010,db.get())))
            run(module.on_player_death,module_id,{main_pc()});
    }else {
        run(target->on_death,victim,{by});
        if(lock&&!target->removed&&target->locked){
            target->locked=false;
            run(target->on_unlock,victim,{by});
            if(!target->removed&&!target->locked)
                open_for(victim,by);
        }
    }
    for(auto& [id,e]:entities)if(e.target==victim)e.target=0;
}
void Campaign::attack(Id source,Id target) {
    auto a=get(source),b=get(target);
    if(!a||a->kind!=ObjectKind::Creature||!b||a==b||a->dying||b->dying||!a->active||!b->active)return;
    if(a->target==target)return;
    a->target=target;a->last_enemy=target;b->last_enemy=source;
    // Passive companions still take the hit and receive OnPhysicalAttacked,
    // but must not break formation to chase the attacker on their own.
    const bool passive=party_ai==2&&target!=leader&&party_member(target);
    if(!passive&&!b->target&&b->kind==ObjectKind::Creature)b->target=source;
    run(b->on_attacked,target,{source});
}
void Campaign::tick_combat(float dt) {
    auto roll=[&](int sides){return std::uniform_int_distribution<int>(1,std::max(1,sides))(rng);};
    auto mod=[](int score){return ability_mod(static_cast<Byte>(std::clamp(score,0,255)));};
    // A scripted conversation may pause until a nearby fight resolves.
    // Only opposing NPCs already in the same engagement can continue then.
    const bool staged=talk.cursor.active&&talk.paused;
    if(!busy()&&!minigame_command&&!restricted){
        // 0877 server party update. Only encounters involving this party
        // count. Distant fights between NPCs should not disable recovery.
        bool combat=false,down=false;
        auto living=get(leader);
        for(auto id:story.party){
            auto member=get(id);
            if(!member||!member->active)continue;
            if(member->dying){down=true;continue;}
            if(!living||living->dying||!living->active){living=member;leader=id;}
            if(auto foe=get(member->target);foe&&foe->active&&!foe->dying)combat=true;
        }
        if(living&&!living->dying&&!combat)for(const auto& [id,e]:entities){
            if(e.kind!=ObjectKind::Creature||e.removed||!e.active||e.dying||party_member(id))continue;
            if(party_member(e.target)){combat=true;break;}
            if(!down||peaceful<5||reputation(living,&e)>10)continue;
            if(std::hypot(living->pose.x-e.pose.x,living->pose.y-e.pose.y)<12&&
               (perception(living,&e)&1)){combat=true;break;}
        }
        peaceful=combat?0:std::min(6.f,peaceful+dt);
        const auto pulse=std::floor(now)!=std::floor(now-dt);
        const auto round=std::floor(now/3)!=std::floor((now-dt)/3);
        unsigned recovered=0;
        for(auto id:story.party){
            auto ally=get(id);
            if(!ally||!ally->active)continue;
            if(ally->dying&&peaceful>5&&living&&!living->dying){
                ally->dying=false;ally->hp=1;ally->killed_by=0;ally->last_enemy=0;
                ally->target=0;ally->anim_time=ally->cooldown=0;ally->animation=-1;ally->animation_start=now;ally->animation_loop=false;
                if(std::hypot(ally->pose.x-living->pose.x,ally->pose.y-living->pose.y)>4){
                    ally->pose=living->pose;
                    auto nearby=living->pose;
                    nearby.x+=++recovered==1?1.1f:-1.1f;
                    if(navigate)advance(*ally,nearby,1.1f);
                }
                notification=ally->name+" regained consciousness";
            }
            if(ally->dying)continue;
            if(pulse&&!combat&&ally->force<ally->max_force)++ally->force;
            if(round){
                auto worn=gear.stats(*this,*ally);
                if(worn.regeneration>0)ally->hp=std::min(ally->max_hp,ally->hp+worn.regeneration);
                if(worn.force_regeneration>0)ally->force=std::min(ally->max_force,ally->force+worn.force_regeneration);
            }
        }
    }
    // Scripts can wait for several deaths while a conversation is paused.
    // After the first kill the defender loses its target, and the usual
    // perception loop is suspended. Retain only nearby, engaged attackers.
    std::map<Id,Id> opponents;
    if(staged)for(const auto& [id,e]:entities) {
        if(!e.target||e.dying||!e.active||e.removed||e.kind!=ObjectKind::Creature||
           party_member(id)||party_member(e.target))continue;
        auto other=get(e.target);
        if(other&&!other->dying&&other->active&&std::hypot(other->pose.x-e.pose.x,other->pose.y-e.pose.y)<=3.f&&
           reputation(other,&e)<=10)opponents.emplace(e.target,id);
    }
    auto limit=next_id;
    for(auto& [id,e]:entities) {
        if(id>=limit||!movies.empty()||!transition.module.empty()||
           (talk.cursor.active&&!talk.paused)||staged!=talk.cursor.active)break;
        if(e.removed||e.kind!=ObjectKind::Creature||!e.active||e.dying)continue;
        if(staged){
            if(party_member(id))continue;
            auto& p=entities.at(leader).pose;
            if(std::hypot(p.x-e.pose.x,p.y-e.pose.y)>42)continue;
            auto foe=get(e.target);
            if(!foe||foe->dying||!foe->active){
                auto current=opponents.find(id);
                if(current!=opponents.end())foe=get(current->second);
                else {
                    foe=get(e.last_enemy);
                    if(!foe||e.min_one_hp==foe->min_one_hp||
                       std::hypot(foe->pose.x-e.pose.x,foe->pose.y-e.pose.y)>3.f)continue;
                }
            }
            if(!foe||foe->dying||!foe->active||party_member(foe->id)||
               (foe->target!=id&&foe->last_enemy!=id)||reputation(&e,foe)>10)continue;
            e.target=foe->id;
        }
        e.cooldown=std::max(0.f,e.cooldown-dt);
        if(!e.target)continue;
        auto t=get(e.target);
        if(!t||t->dying||!t->active){e.target=0;continue;}
        if(e.cooldown>0)continue;
        const auto buff=magic.stats(e.id),protection=magic.stats(t->id);
        if(buff.disabled)continue;
        const auto w=gear.stats(*this,e,t);
        float dx=t->pose.x-e.pose.x,dy=t->pose.y-e.pose.y;
        auto distance=std::hypot(dx,dy);
        if(distance>.001f){e.pose.dir_x=dx/distance;e.pose.dir_y=dy/distance;}
        bool in_sight=!line_of_sight||distance<=1.8f||line_of_sight(e.pose,t->pose);
        if(distance>std::max(1.8f,w.main.range)||!in_sight) {
            if(stationary(e)){e.target=0;continue;}
            if(!buff.rooted) {
                const float step=std::min(3.4f*dt*buff.speed,distance-.5f);
                advance(e,t->pose,step);
            }
            continue;
        }
        e.cooldown=3;e.anim_time=1.4f;e.animation=-3;e.animation_start=now;e.animation_loop=false;
        const auto defense=gear.stats(*this,*t,&e);
        int dex=mod(t->abilities[Dex]+defense.abilities[Dex]+protection.abilities[Dex]);
        if(protection.disabled)dex=std::min(0,dex);
        if(defense.dex_cap>=0)dex=std::min(dex,defense.dex_cap);
        const int ac=10+t->natural_ac+defense.armor+protection.armor+dex;
        const int base=base_attack(e);
        const int deflect=base_attack(*t)+defense.deflection+protection.deflection;
        const bool front=dx*t->pose.dir_x+dy*t->pose.dir_y<=0;
        // The attacker's position must be behind the victim, or the victim
        // must be unable to defend. Sneak dice never multiply on critical hits.
        int sneak=0;
        if(distance<=10&&!defense.immune(30)&&(protection.disabled||
            e.stealth||buff.invisible||dx*t->pose.dir_x+dy*t->pose.dir_y>.5f*distance)){
            auto trained=[&](const std::vector<int>& feats){
                for(int feat:feats)if(feat>=60&&feat<=69)sneak=std::max(sneak,feat-59);
            };
            trained(e.feats);trained(w.feats);
        }
        e.stealth=false;
        auto strike=[&](const WeaponStats& weapon,bool offhand) {
            // A damage callback can stop a duel, open a dialogue or swap
            // opponents. Do not deliver the rest of a flurry to the old one.
            if(!get(t->id)||t->dying||e.dying||e.removed||e.target!=t->id||
               !t->active||!e.active||(!staged&&busy()))return;
            const int str=mod(e.abilities[Str]+w.abilities[Str]+buff.abilities[Str]);
            const auto aim=mod(e.abilities[Dex]+w.abilities[Dex]+buff.abilities[Dex]);
            const bool saber=weapon.base_item>=8&&weapon.base_item<=10;
            const int bonus=base+buff.attack+weapon.attack+(weapon.ranged?aim:saber?std::max(aim,str):str);
            int d20=roll(20);
            bool hit=buff.assured_hit||d20==20||(d20>1&&d20+bonus>=ac);
            bool deflected=weapon.ranged&&protection.assured_deflection;
            bool reflected=false;
            // An opposed check can return even a shot that would miss AC.
            if(weapon.ranged&&front&&defense.can_deflect&&!protection.disabled&&!buff.assured_hit){
                int margin=roll(20)+deflect-(d20+bonus);
                deflected=deflected||margin>0;
                reflected=margin>=10;
            }
            if(deflected)hit=false;
            if(hit&&std::max(protection.concealment,buff.miss_chance)>0)
                hit=roll(100)>std::max(protection.concealment,buff.miss_chance);
            e.last_attack_action=3;
            e.last_attack_result=hit?(buff.assured_hit?3:1):(deflected?9:4);
            if(!hit){
                if(attack_event)attack_event(id,t->id,e.last_attack_result,weapon.ranged,offhand);
                if(party_member(id)||party_member(t->id))
                    notification=deflected?t->name+(reflected?" reflected the shot":" deflected the shot"):e.name+" missed";
                if(reflected&&!weapon.no_damage){
                    int value=weapon.flat+buff.damage;
                    for(int i=0;i<weapon.dice;++i)value+=roll(weapon.die);
                    for(auto [num,sides]:weapon.bonus_dice)for(int i=0;i<num;++i)value+=roll(sides);
                    // The bolt returns to its source. Only the original
                    // shooter's resistance and shield can absorb that hit.
                    value=w.resist(std::max(1,value),weapon.damage_type);
                    value=magic.absorb(id,value,weapon.damage_type);
                    if(attack_event)attack_event(t->id,id,1,true,false);
                    damage(id,adjusted_damage(id,value),t->id,weapon.damage_type);
                }
                return;
            }
            int amount=weapon.flat+buff.damage;
            for(int i=0;i<weapon.dice;++i)amount+=roll(weapon.die);
            if(str<0)amount+=str;
            else if(!weapon.ranged)amount+=offhand?str/2:str;
            const auto natural=21-gear.base(weapon.base_item).critical;
            const int threat=std::max(2,weapon.critical-natural*buff.critical_tier);
            if(t->kind==ObjectKind::Creature&&!defense.immune(31)&&d20>=threat&&roll(20)+bonus>=ac){
                amount*=weapon.multiplier;e.last_attack_result=2;
                for(auto [num,sides]:weapon.critical_dice)for(int i=0;i<num;++i)amount+=roll(sides);
            }
            for(auto [num,sides]:weapon.bonus_dice)for(int i=0;i<num;++i)amount+=roll(sides);
            for(int i=0;i<sneak;++i)amount+=roll(6);
            amount=weapon.no_damage?0:defense.resist(std::max(1,amount),weapon.damage_type);
            amount=adjusted_damage(t->id,magic.absorb(t->id,amount,weapon.damage_type));
            if(party_member(id)||party_member(t->id)){
                const int after=hp_after_hit(*this,*t,amount).value_or(t->hp);
                notification=e.name+" hit "+t->name+" for "+std::to_string(std::max(0,t->hp-after));
            }
            if(attack_event)attack_event(id,t->id,e.last_attack_result,weapon.ranged,offhand);
            damage(t->id,amount,id,weapon.damage_type);
            if(!t->removed&&!t->dying)magic.on_hit(*this,id,t->id,weapon);
        };
        strike(w.main,false);
        for(int extra=0;extra<std::min(5,buff.attacks);++extra)strike(w.main,false);
        if(w.dual)strike(w.off,true);
        run(e.on_end_round,id,{t->id});
    }
}
}
