// SPDX-License-Identifier: GPL-3.0-or-later
#include "campaign.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace k1 {
namespace {
float dist(const Pose& a,const Pose& b){
    return std::hypot(a.x-b.x,a.y-b.y);
}
void face(Pose& a,const Pose& b){
    float length=dist(a,b);
    if(length>.001f){a.dir_x=(b.x-a.x)/length;a.dir_y=(b.y-a.y)/length;}
}
}
std::size_t Campaign::pending() const {
    std::size_t count=timers.size();
    for(const auto& it:queues)count+=it.second.size();
    return count;
}
void Campaign::schedule(const ncs::Call& c) {
    auto& jobs=queues[c.self];
    // A deliberate action replaces any idle wandering.
    std::erase_if(jobs,[](const Task& t){return t.type=="ActionRandomWalk";});
    if(jobs.size()>=256)throw std::runtime_error("Object action queue full");
    jobs.push_back({c.self,now,std::string(c.name),c.args,c.action,context});
}
int Campaign::current_action(Id id) const {
    const auto actor=get(id);
    if(!actor)return 65535;
    auto queue=queues.find(id);
    if(queue==queues.end()||queue->second.empty())return actor->target?3:65534;
    const auto& n=queue->second.front().type;
    if(n.find("Move")!=n.npos||n.find("Jump")!=n.npos||n=="ActionRandomWalk")return 0;
    if(n=="ActionPickUpItem"||n=="ActionTakeItem")return 1;
    if(n=="ActionPutDownItem"||n=="ActionGiveItem")return 2;
    if(n=="ActionAttack")return 3;
    if(n.find("CastSpell")!=n.npos)return 4;
    if(n=="ActionOpenDoor")return 5;
    if(n=="ActionCloseDoor")return 6;
    if(n=="ActionStartConversation")return 7;
    if(n=="ActionUnlockObject")return 13;
    if(n=="ActionLockObject")return 14;
    if(n=="ActionInteractObject")return 15;
    if(n=="ActionForceFollowObject")return 35;
    if(n=="ActionWait"||n=="ActionPlayAnimation")return 36;
    if(n=="ActionFollowLeader")return 38;
    return 65535;
}
void Campaign::perceive(){
    // Script handlers can change the world. Compute transitions before delivery.
    std::vector<Id> creatures;
    for(const auto& [id,e]:entities)if(!e.removed&&e.active&&!e.dying&&e.kind==ObjectKind::Creature)
        creatures.push_back(id);
    std::map<std::pair<Id,Id>,int> visible;
    for(auto from:creatures){
        auto observer_entity=get(from);
        if(observer_entity->on_notice.empty())continue;
        for(auto target:creatures){
            if(target==from)continue;
            if(auto status=perception(observer_entity,get(target)))visible[{from,target}]=status;
        }
    }
    auto prior=std::move(perceived);
    perceived=std::move(visible);
    auto notify=[&](std::pair<Id,Id> key,int change) {
        if(auto e=get(key.first);e&&e->active&&!e->dying)
            run(e->on_notice,e->id,{key.second,0,change});
    };
    for(const auto& [key,status]:perceived){
        auto it=prior.find(key);
        int old=it!=prior.end()?it->second:0;
        if(status!=old)notify(key,(status&~old)|((old&~status)<<2));
    }
    for(const auto& [key,status]:prior)if(!perceived.count(key))notify(key,status<<2);
}
bool Campaign::task_step(Task& task,float dt) {
    auto actor=get(task.owner);
    if(!actor)return true;
    if(magic.task(*this,task))return true;
    auto& n=task.type;
    auto& a=task.args;
    auto who=[&](std::size_t i){return a.at(i).object;};
    auto number=[&](std::size_t i){return a.at(i).i;};
    auto delay=[&](float seconds){
        if(!task.started){task.at=now+std::max(0.f,seconds);task.started=true;}
        return now>=task.at;
    };
    if(task.action){execute(n,actor->id,task.event,task.action);return true;}
    if(n=="Listen"){
        if(actor->active&&!actor->dying)run(actor->on_dialogue,actor->id,task.event);
        return true;
    }
    if(n=="DestroyObject"){remove(actor->id);return true;}
    if(n=="ActionWait")return delay(a.at(0).f);
    if(n=="ActionRandomWalk"){
        if(actor->dying||actor->walk_rate==1||actor->target||!actor->active)return true;
        auto& p=actor->pose;
        if(!task.started){
            for(int attempt=0;attempt<6;++attempt){
                auto angle=std::uniform_real_distribution<float>(0,6.2831853f)(rng);
                auto radius=std::uniform_real_distribution<float>(1,4)(rng);
                Pose q=p;
                q.x+=std::cos(angle)*radius;q.y+=std::sin(angle)*radius;
                if(line_of_sight&&!line_of_sight(p,q))continue;
                a.push_back(ncs::Value::vector(q.x,q.y,q.z));
                task.started=true;task.at=now+6;
                break;
            }
            if(!task.started)return true;
        }
        auto q=a.at(0).v;
        Pose dest{q.x,q.y,q.z};
        auto d=dist(p,dest);
        if(d<.06f||now>=task.at)return true;
        auto stats=magic.stats(actor->id);
        if(stats.disabled||stats.rooted)return true;
        auto step=std::min(d,dt*1.8f*stats.speed);
        advance(*actor,dest,step);
        return dist(p,dest)<.06f;
    }
    if(n=="ActionPlayAnimation") {
        if(!task.started){actor->animation=number(0);actor->anim_time=a.at(2).f;}
        // A zero duration requests one animation cycle. Consuming it
        // immediately can spin scripts that restart from user events.
        return delay(a.at(2).f>0?a.at(2).f:1.f/std::max(.1f,a.at(1).f));
    }
    if(n=="ActionStartConversation") {
        if(talk.cursor.active)return false;
        auto other=get(who(0));
        if(!other)return true;
        if(other!=actor)face(actor->pose,other->pose);
        auto owner=(party_member(actor->id)&&!party_member(other->id))?other:actor;
        start_talk(owner->id,a.at(1).s);
        return true;
    }
    if(n=="ActionJumpToLocation"){actor->pose=locations[who(0)];return true;}
    if(n=="ActionJumpToObject"){if(auto e=get(who(0)))actor->pose=e->pose;return true;}
    if(n=="ActionMoveToObject"||n=="ActionMoveToLocation"||n=="ActionMoveAwayFromObject"||
       n=="ActionMoveAwayFromLocation"||n=="ActionForceMoveToObject"||n=="ActionForceMoveToLocation"||
       n=="ActionForceFollowObject"||n=="ActionFollowLeader") {
        bool loc=n.find("Location")!=n.npos,away=n.find("Away")!=n.npos;
        bool follow=n.find("Follow")!=n.npos;
        if(n=="ActionFollowLeader"&&(solo||actor->id==leader||actor->target))return true;
        auto target=n=="ActionFollowLeader"?leader:who(0);
        if(!loc&&!get(target))return true;
        auto dest=loc?locations[target]:get(target)->pose;
        auto range=follow?(a.size()>1?std::max(1.f,a[1].f):1.5f):a.size()>2&&!loc?a[2].f:away?a.at(2).f:.08f;
        auto& p=actor->pose;float length=dist(p,dest);
        if((away?length>=range:length<=range)||length<.001f)return true;
        if(!task.started){
            task.started=true;
            auto timeout=n=="ActionForceMoveToObject"?a.at(3).f:n=="ActionForceMoveToLocation"?a.at(2).f:30.f;
            task.at=now+std::max(0.f,timeout);
        }
        auto stats=magic.stats(actor->id);
        if(stats.disabled||stats.rooted)return now>=task.at;
        float delta=std::min(std::abs(length-range),dt*(follow||number(1)?4.3f:1.8f)*stats.speed);
        auto approach=dest;
        if(away){
            approach.x=p.x+(p.x-dest.x)/length*3;
            approach.y=p.y+(p.y-dest.y)/length*3;
            approach.z=p.z;
        }
        advance(*actor,approach,delta);
        return now>=task.at || (away?dist(p,dest)>=range-.001f:dist(p,dest)<=range+.001f);
    }
    if(n=="ActionOpenDoor"||n=="ActionCloseDoor"){open_object(who(0),n=="ActionOpenDoor");return true;}
    if(n=="ActionInteractObject"){interact(who(0));return true;}
    if(n=="ActionUnlockObject"){unlock(who(0));return true;}
    if(n=="ActionLockObject"){if(auto e=get(who(0)))e->locked=true;return true;}
    if(n=="ActionAttack"){attack(actor->id,who(0));return true;}
    if(n=="ActionSurrenderToEnemies"){surrender(actor->id);return true;}
    if(n=="ActionEquipItem"||n=="ActionUnequipItem"){
        if(n=="ActionUnequipItem")equip(actor->id,who(0),0);
        else if(number(1)>=0&&number(1)<31)equip(actor->id,who(0),1u<<number(1));
        return true;
    }
    if(n=="ActionEquipMostDamagingMelee"||n=="ActionEquipMostDamagingRanged"||n=="ActionEquipMostEffectiveArmor") {
        Id best=0;int score=-1;
        bool armor=n=="ActionEquipMostEffectiveArmor";auto mask=armor?2u:16u;
        for(auto id:actor->inventory) {
            auto e=get(id);if(!e)continue;
            auto& b=gear.base(e->item.base_item);
            if(!(b.mask&mask)||(!armor&&b.ranged!=(n=="ActionEquipMostDamagingRanged"))||!gear.allowed(*actor,*e))continue;
            int value=armor?b.armor:b.dice*(1+b.die);
            if(value>score){score=value;best=id;}
        }
        if(best)equip(actor->id,best,mask);
        return true;
    }
    if(n=="ActionPickUpItem"||n=="ActionTakeItem"){transfer(who(0),actor->id);return true;}
    if(n=="ActionGiveItem"){transfer(who(0),who(1));return true;}
    if(n=="ActionSpeakString"){signal_speech(actor->id,a.at(0).s,number(1));return true;}
    if(n=="ActionSpeakStringByStrRef"||n=="ActionBarkString"){speak({},number(0));return true;}
    if(n=="ActionUseSkill"){
        auto target=get(who(1));
        if(!target)return true;
        if(number(0)==6){unlock(target->id);return true;}
        if(number(0)==1&&target->trap){
            const auto skill=actor->skills[1]+gear.stats(*this,*actor).skills[1]+magic.stats(actor->id).skills[1];
            if(skill>0&&skill+20>=target->disarm_dc){
                target->trap=false;
                run(target->on_disarm,target->id,{actor->id});
            }else run(target->on_trap,target->id,{actor->id});
            return true;
        }
        if(number(0)==0||number(0)==5){run(target->on_used,target->id,{actor->id});return true;}
    }
    ++missing[n];return true;
}
void Campaign::tick_tasks(float dt) {
    // Detach before dispatch. Commands are allowed to erase their own queue
    // and to add tasks to another object while the world is being updated.
    const auto limit=timers.size();
    for(std::size_t i=0;i<limit&&!timers.empty();++i) {
        auto task=std::move(timers.front());timers.pop_front();
        if(task.at>now){timers.push_back(std::move(task));continue;}
        try{task_step(task,dt);}catch(const std::exception& e){report(task.type+" "+e.what());}
    }
    std::vector<Id> owners;
    for(const auto& [id,q]:queues)if(!q.empty())owners.push_back(id);
    for(auto id:owners)for(int budget=0;budget<32;++budget) {
        if(queues[id].empty())break;
        auto task=std::move(queues[id].front());queues[id].pop_front();
        try {
            if(!task_step(task,dt)){
                queues[id].push_front(std::move(task));break;
            }
        }catch(const std::exception& e){report(task.type+" "+e.what());}
        if(!movies.empty()||!transition.module.empty())return;
    }
}
bool Campaign::unlock(Id id) {
    auto e=get(id),pc=get(leader);
    if(!e||!pc)return false;
    if(!e->locked)return true;
    auto key=e->key_name.empty()?0:owned(leader,e->key_name);
    if(!key&&leader!=player&&!e->key_name.empty())key=owned(player,e->key_name);
    if(!key&&(e->key_required||pc->skills[6]<=0||pc->skills[6]+20<e->open_dc)){
        run(e->on_fail_to_open,id,{leader});
        if(!e->locked)return true;
        notification="Locked";return false;
    }
    if(key&&e->remove_key)remove(key);
    e->locked=false;
    run(e->on_unlock,id,{leader});
    return true;
}
bool Campaign::open_object(Id id,bool open) {
    auto e=get(id);
    if(!e||e->open==open)return e!=nullptr;
    if(open&&e->locked&&!unlock(id))return false;
    e->last_user=leader;e->open=open;
    run(open?e->on_open:e->on_closed,id,{leader});
    return true;
}
bool Campaign::interact(Id id) {
    auto e=get(id),pc=get(leader);
    if(!e||!pc||busy()||now<input_after)return false;
    face(pc->pose,e->pose);e->last_user=leader;
    switch(e->kind) {
        case ObjectKind::Door:
            if(!e->on_click.empty()){run(e->on_click,id,{leader});if(busy()||!queues[id].empty())return true;}
            if(!e->open)return open_object(id);
            if(!e->linked_module.empty()){transition={e->linked_module,e->linked_to,{}};return true;}
            return open_object(id,false);
        case ObjectKind::Placeable:
            if(!e->on_used.empty())run(e->on_used,id,{leader});
            if(busy())return true;
            if(e->has_inventory){
                if(!open_object(id))return false;
                loot=id;return true;
            }
            if(!e->conversation.empty())start_talk(id,e->conversation);
            return true;
        case ObjectKind::Creature:
            if(e->dying){loot=id;return true;}
            if(reputation(pc,e)<=10&&!party_member(id)){attack(leader,id);return true;}
            if(!e->on_dialogue.empty())run(e->on_dialogue,id,{leader,0,-1});
            else start_talk(id,e->conversation);
            break;
        case ObjectKind::Item:transfer(id,leader);break;
        default:return false;
    }
    tick_tasks(0);process_talk();return true;
}
Id Campaign::nearest_usable(float radius) const {
    auto pc=get(leader);if(!pc)return 0;
    Id found=0;
    for(const auto& [id,e]:entities){
        if(id==leader||e.removed||!e.active||e.owner||std::abs(e.pose.z-pc->pose.z)>2.1f)continue;
        if(e.kind==ObjectKind::Creature){
            if(e.dying&&e.inventory.empty())continue;
        } else if(e.kind!=ObjectKind::Door && e.kind!=ObjectKind::Item &&
                  !(e.kind==ObjectKind::Placeable && (e.usable||e.has_inventory||!e.on_used.empty())))continue;
        auto d=dist(e.pose,pc->pose);
        const float dot=(e.pose.x-pc->pose.x)*pc->pose.dir_x+(e.pose.y-pc->pose.y)*pc->pose.dir_y;
        if(dot<0&&d>.8f)continue;
        if(d<radius){radius=d;found=id;}
    }
    return found;
}
void Campaign::move_to(float x,float y,float z,float yaw){
    auto pc=get(leader);if(!pc||busy())return;
    pc->pose={x,y,z,std::sin(yaw),std::cos(yaw),0};
    for(auto& [id,e]:entities){
        if(e.removed||!e.active||e.kind!=ObjectKind::Trigger)continue;
        bool entered=e.contains(x,y) && std::abs(e.pose.z-z)<3.f;
        if(entered&&inside.insert(id).second) {
            run(e.on_enter,id,{leader});
            if(!busy()&&!e.linked_module.empty())transition={e.linked_module,e.linked_to,{}};
        }
        if(!entered&&inside.erase(id)) run(e.on_exit,id,{leader});
        if(busy())break;
    }
}
void Campaign::companions(float dt,bool assess) {
    if(restricted||busy()||minigame_command||now<input_after)return;
    auto pc=get(leader);
    if(!pc||pc->dying)return;
    auto available=[&](const Entity& actor){
        if(!actor.active||actor.removed||actor.dying||!actor.commandable||actor.target)return false;
        // The game's generic scripts reserve local booleans 60..62 for
        // commoners, spectators, and actors with AI deliberately disabled.
        for(int bit:{60,61,62})if(auto flag=actor.flags.find(bit);flag!=actor.flags.end()&&flag->second)return false;
        auto it=queues.find(actor.id);
        return it==queues.end()||it->second.empty();
    };
    const auto party=story.party;
    if(!solo)for(auto id:party){
        auto e=get(id);
        if(!e||id==leader||!available(*e))continue;
        auto stats=magic.stats(id);
        if(stats.disabled)continue;
        if(assess&&party_ai!=2){
            Id choice=0;
            float best=18;
            for(auto& [enemy,foe]:entities){
                if(foe.kind!=ObjectKind::Creature||!foe.active||foe.removed||foe.dying||party_member(enemy))continue;
                if(party_ai==1&&!party_member(foe.target)&&pc->target!=enemy)continue;
                float d=dist(e->pose,foe.pose);
                if(d>18||reputation(e,&foe)>10||!(perception(e,&foe)&1))continue;
                if(pc->target==enemy)d-=18;
                if(d<best){best=d;choice=enemy;}
            }
            if(choice){attack(id,choice);continue;}
        }
        if(stats.rooted||e->walk_rate==1)continue;
        float d=dist(e->pose,pc->pose);
        if(d<=1.65f)continue;
        float pace=d>6?6.f:d>2.6f?4.4f:2.2f;
        advance(*e,pc->pose,std::min(d-1.65f,dt*pace*stats.speed));
    }
    // An NPC's authored perception script owns its response to the party.
    // Only unguided, hostile creatures need the generic reaction here.
    if(!assess)return;
    auto maximum=next_id;
    for(auto& [id,e]:entities){
        if(id>=maximum||busy())break;
        if(e.kind!=ObjectKind::Creature||!e.on_notice.empty()||!e.on_heartbeat.empty()||
           party_member(id)||!available(e)||magic.stats(id).disabled)continue;
        for(auto member:party) {
            auto target=get(member);
            if(target&&reputation(&e,target)<=10&&(perception(&e,target)&1)){
                attack(id,member);break;
            }
        }
    }
}
void Campaign::tick(float seconds) {
    if(!began||!movies.empty()||!transition.module.empty()||!std::isfinite(seconds))return;
    float dt=std::clamp(seconds,0.f,.25f);
    now+=dt;
    magic.tick(*this,dt);
    tick_tasks(dt);process_talk();
    if(busy())return;
    const bool assess=now>=next_notice;
    if(assess) {
        next_notice=now+.5;
        perceive();
        if(busy())return;
    }
    if(now>=next_heartbeat) {
        next_heartbeat=now+6;
        run(module.on_module_heartbeat,module_id);
        auto max=next_id;
        for(auto& [id,e]:entities) {
            if(id>=max)break;
            if(e.active&&!e.removed&&!e.dying&&!e.on_heartbeat.empty())run(e.on_heartbeat,id);
        }
    }
    companions(dt,assess);
    tick_combat(dt);
}
}
