// SPDX-License-Identifier: GPL-3.0-or-later
#include "campaign.hpp"
#include "animation.hpp"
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
bool can_use_tool(const Campaign& game,const Entity& actor,const Entity& target){
    return game.party_member(actor.id) && !game.busy() && !game.restricted &&
           actor.commandable && !actor.target && !actor.dying &&
           actor.anim_time<=0 && !actor.animation_loop && dist(actor.pose,target.pose)<=3.5f;
}
void change_open_state(Campaign& game,Entity& e,bool open,Id user){
    if(e.open==open)return;
    e.last_user=user;e.open=open;
    game.run(open?e.on_open:e.on_closed,e.id,{user});
}
void animate_trap(Entity& trap,int animation,double now){
    if(trap.kind!=ObjectKind::Trigger)return;
    trap.animation=animation;
    trap.animation_start=now;
    trap.animation_loop=false;
    trap.animation_rate=1;
    // Hidden traps have no model until the next scene refresh. The
    // renderer shortens this bound to the actual MDL clip length.
    trap.anim_time=15.f;
}
void activate_trap(Campaign& game,Entity& trap,const std::string& sound){
    if(!sound.empty()&&game.sound_queue.size()<64)game.sound_queue.push_back(sound);
    animate_trap(trap,trap_motion::activate,game.now);
}
bool native_rockfall(Campaign& game,Entity& trap,const TwoDA& table,
                     const std::string& script,const std::string& sound){
    // The PC tombs provide one-shot emitter models and a roof collapse
    // sound, but neither NCS. The ordinary mine script handles types 0–11.
    if(trap.kind!=ObjectKind::Trigger||!trap.trap_once)return false;
    const auto& model=table.get(trap.trap_type,"model");
    const bool first=script=="k_kor_rocks01"&&model=="v_mndeadfall_1"&&
        (trap.resref=="k_kor_rockfalltr"||trap.resref=="k_kor_deadrocktr");
    const bool second=script=="k_kor_rocks02"&&model=="v_mndeadfall_2"&&trap.resref=="k_kor_rockfall2";
    if((!first&&!second)||!game.db->has(sound,4))return false;
    // A hidden trigger has no rig yet. Give it the actual clip lifetime
    // from the first simulation tick, including before a save or redraw.
    std::size_t budget=4*1024*1024;
    const auto clip=motion::load_hook(*game.db,model,{},budget);
    const auto length=motion::duration(clip,"activate");
    if(!(length>0))return false;
    activate_trap(game,trap,sound);
    trap.anim_time=length;
    return true;
}
bool overlaps(const ObjectSpawn& area,const Pose& p){
    if(!area.contains(p.x,p.y))return false;
    // GIT trigger polygons describe a footprint. Their edit-plane height
    // can be well above the walkmesh (7.5 m in the Dantooine ruins).
    // Keep a floor check for mines, including those placed by the party.
    if(!area.trap)return true;
    auto lower=area.pose.z,upper=lower;
    for(const auto& v:area.polygon){lower=std::min(lower,v.z);upper=std::max(upper,v.z);}
    return p.z>=lower-3&&p.z<=upper+3;
}
bool crossed(const ObjectSpawn& area,const Pose& a,const Pose& b){
    // A single frame of movement can span an entire narrow trigger.
    // Locate the first two distinct boundary intersections and check
    // their midpoint to reject tangencies.
    if(area.polygon.size()<3)return false;
    const float dx=b.x-a.x,dy=b.y-a.y;
    float first=2,second=2;
    auto prev=&area.polygon.back();
    for(const auto& vertex:area.polygon){
        float x=prev->x-a.x,y=prev->y-a.y;
        float sx=vertex.x-prev->x,sy=vertex.y-prev->y;
        prev=&vertex;
        float den=dx*sy-dy*sx;
        if(std::abs(den)<1e-7f)continue;
        float u=(x*dy-y*dx)/den;
        if(u<0||u>1)continue;
        float t=(x*sy-y*sx)/den;
        if(t<0||t>1||std::abs(t-first)<1e-5f)continue;
        if(t<first){second=first;first=t;}
        else if(t<second)second=t;
    }
    float t=(first+second)*.5f;
    return second<=1&&overlaps(area,{a.x+dx*t,a.y+dy*t,a.z+(b.z-a.z)*t});
}
}
std::size_t Campaign::pending() const {
    std::size_t count=timers.size();
    for(const auto& it:queues)count+=it.second.size();
    return count;
}
void Campaign::schedule(const ncs::Call& c) {
    // During a cutscene an NPC can cross a speaker trigger. Some trigger
    // scripts launch the speaker's default conversation even when their
    // player-only setup was skipped. Discard that incidental self-talk,
    // while keeping explicit dialogue chains and party checkpoints.
    if(c.name=="ActionStartConversation"&&talk.cursor.active&&c.args.size()>=2&&
       c.args[0].object==c.self&&c.args[1].s.empty()&&!party_member(context.who)){
        auto entrant=get(context.who);
        if(entrant&&entrant->kind==ObjectKind::Creature)
            for(auto& pair:entities){
                auto& source=pair.second;
                if(source.kind==ObjectKind::Trigger&&source.on_enter==running)return;
            }
    }
    auto& jobs=queues[c.self];
    // A deliberate action replaces any idle wandering.
    std::erase_if(jobs,[](const Task& t){return t.type=="ActionRandomWalk";});
    // Pursuit heartbeats renew a run to within firing range every few
    // seconds, including when a door blocks the route. Keep the latest
    // party target in place of the obsolete chase. Never coalesce across
    // another action, a change in range, or a scripted walking sequence.
    if(c.name=="ActionMoveToObject"&&!jobs.empty()&&c.args.size()==3&&
       c.args[1].i&&c.args[2].f>3.f&&party_member(c.args[0].object)&&!party_member(c.self)){
        const auto& prior=jobs.back();
        if(prior.type==c.name&&prior.args.size()==3&&prior.args[1].i&&
           prior.args[2].f==c.args[2].f&&party_member(prior.args[0].object))
            jobs.pop_back();
    }
    // Multiple hits in one combat round can cause a script to post the
    // same cutscene twice. The second copy can outlive its dialogue owner
    // and wait forever for a resume command. Preserve later or distinct calls.
    if(c.name=="ActionStartConversation"&&!jobs.empty()){
        const auto& last=jobs.back();
        if(!last.started&&last.at==now&&last.type==c.name&&
           std::equal(c.args.begin(),c.args.end(),last.args.begin(),last.args.end(),
             [](const ncs::Value& a,const ncs::Value& b){
                 return a.kind==b.kind&&a.object==b.object&&a.i==b.i&&a.f==b.f&&a.s==b.s;
             }))return;
    }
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
    if(n=="ActionAttack"||n=="CutsceneAttack")return 3;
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
    for(auto& [id,e]:entities)if(!e.removed&&e.active&&!e.dying&&e.kind==ObjectKind::Creature){
        if(e.stealth&&e.target)e.stealth=false;
        creatures.push_back(id);
    }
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
        if(status!=old){
            if((status&~old&1)&&stealth_enabled&&party_member(key.second)){
                auto subject=get(key.second);
                if(subject&&subject->stealth&&reputation(get(key.first),subject)<=10)
                    stealth_xp=std::max(0,stealth_xp-stealth_decrement);
            }
            notify(key,(status&~old)|((old&~status)<<2));
        }
    }
    for(const auto& [key,status]:prior)if(!perceived.count(key))notify(key,status<<2);
}
void Campaign::play_animation(Entity& actor,int id,float rate,float seconds){
    rate=std::isfinite(rate)&&rate>0?std::clamp(rate,.01f,100.f):1.f;
    if(!std::isfinite(seconds))seconds=0;
    float duration=animation_duration?animation_duration(actor.id,id,rate,seconds):seconds;
    if(!std::isfinite(duration)||duration==0)duration=1.f/rate;
    actor.animation=id;
    actor.animation_start=now;
    actor.animation_rate=rate;
    actor.animation_loop=duration<0;
    actor.anim_time=std::max(0.f,duration);
    if(actor.kind==ObjectKind::Placeable){
        if(id==200||id==201)actor.animation_state=id==200?4:5;
        if(id==202||id==203){
            actor.open=id==202;
            actor.animation_state=actor.open?1:2;
        }
    }
}
bool Campaign::task_step(Task& task,float dt,std::vector<Id>* timer_removals) {
    auto actor=get(task.owner);
    if(!actor)return true;
    // The combat AI can request a spell in response to a hit or at
    // the end of its own round. Use the next attack slot for that spell
    // instead of squeezing another action in just after a weapon strike.
    // Cinematic casts and explicitly timed scripts have their own clock.
    if((task.type=="ActionUseTalentOnObject"||task.type=="ActionUseTalentAtLocation")&&
       !task.args.empty()&&magic.spell_talent(task.args[0].object)){
        if(!actor->active||actor->dying)return true;
        if(task.args.size()<2)return true;
        const auto id=task.args[1].object;
        const Pose* destination=nullptr;
        if(task.type=="ActionUseTalentOnObject"){
            auto target=get(id);
            if(!target||target->dying||!target->active)return true;
            if(target!=actor)destination=&target->pose;
        }else{
            auto p=locations.find(id);
            if(p==locations.end())return true;
            destination=&p->second;
        }
        if(!busy()&&!restricted){
            if(actor->cooldown>dt)return false;
            if(destination&&!magic.talent_in_range(*this,task.args[0].object,actor->pose,*destination)){
                // An ordinary combat AI may queue Lightning while chasing a
                // target far outside its 15 m reach. Approach for at most two
                // rounds. A failed path or a stationary caster releases the
                // queue without consuming Force points or an item charge.
                if(!task.started){task.started=true;task.at=now+6;}
                if(now>=task.at||stationary(*actor))return true;
                if(actor->target)return false; // tick_combat owns the chase
                auto stats=magic.stats(actor->id);
                if(stats.disabled||stats.rooted)return false;
                return !advance(*actor,*destination,3.4f*dt*stats.speed);
            }
        }
    }
    if(magic.task(*this,task))return true;
    auto& n=task.type;
    auto& a=task.args;
    auto who=[&](std::size_t i){return a.at(i).object;};
    auto number=[&](std::size_t i){return a.at(i).i;};
    auto delay=[&](float seconds){
        if(!task.started){task.at=now+std::max(0.f,seconds);task.started=true;}
        return now>=task.at;
    };
    if(task.action){
        // An actor's own queued script waits through stun/fear. World
        // timers and cinematic events must still be delivered on time.
        if(n=="ActionDoCommand"&&!talk.cursor.active&&magic.stats(actor->id).disabled)return false;
        execute(n,actor->id,task.event,task.action,timer_removals);return true;
    }
    if(n=="Listen"){
        if(actor->active&&!actor->dying)run(actor->on_dialogue,actor->id,task.event);
        return true;
    }
    if(n=="DestroyObject"){remove(actor->id);return true;}
    if(n=="ActionWait")return delay(a.at(0).f);
    if(n=="ActionResumeConversation"){
        if(talk.owner==task.event.who)talk.paused=false;
        return true;
    }
    if(n=="CutsceneAttack"){
        auto target=get(who(0));
        if(!target||actor->dying)return true;
        if(!task.started){
            face(actor->pose,target->pose);
            actor->animation=number(1);
            actor->animation_start=now;actor->animation_rate=1;actor->animation_loop=false;
            task.started=true;task.at=now+1;
        }
        actor->anim_time=static_cast<float>(std::max(0.,task.at-now));
        // The impact follows the wind-up. Plot scripts can change damage
        // protection in between, including while a conversation is paused.
        if(now>=task.at-.5&&a.size()==4){
            auto amount=std::max(0,number(3));
            actor->last_attack_action=3;actor->last_attack_result=number(2);
            a.push_back(ncs::Value::integer(1)); // Already resolved, including on resume.
            if(attack_event)attack_event(actor->id,target->id,number(2),gear.stats(*this,*actor).main.ranged,false);
            if(amount>0)damage(target->id,amount,actor->id);
        }
        return now>=task.at;
    }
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
        if(!task.started)play_animation(*actor,number(0),a.at(1).f,a.at(2).f);
        // An indefinite animation plays until another replaces it. Leave
        // the queue free to dispatch that replacement.
        return delay(actor->anim_time);
    }
    if(n=="ActionStartConversation") {
        if(talk.cursor.active)return false;
        auto other=get(who(0));
        if(!other)return true;
        if(other!=actor)face(actor->pose,other->pose);
        auto owner=(party_member(actor->id)&&!party_member(other->id))?other:actor;
        // A placeable can own a staged dialogue even when the initiating
        // NPC has its own dialogue for ordinary player interactions.
        if(actor->kind==ObjectKind::Trigger||actor->kind==ObjectKind::Encounter||
           (a.at(1).s.empty()&&!other->conversation.empty()&&other->conversation!="****"&&
            (other->kind==ObjectKind::Placeable||owner->conversation.empty())))owner=other;
        start_talk(owner->id,a.at(1).s);
        return true;
    }
    if(n=="ActionJumpToLocation"){actor->pose=locations[who(0)];return true;}
    if(n=="ActionJumpToObject"){if(auto e=get(who(0)))actor->pose=e->pose;return true;}
    if(n=="ActionMoveToObject"||n=="ActionMoveToLocation"||n=="ActionMoveAwayFromObject"||
       n=="ActionMoveAwayFromLocation"||n=="ActionForceMoveToObject"||n=="ActionForceMoveToLocation"||
       n=="ActionForceFollowObject"||n=="ActionFollowLeader") {
        if(stationary(*actor))return true;
        bool loc=n.find("Location")!=n.npos,away=n.find("Away")!=n.npos;
        bool follow=n.find("Follow")!=n.npos;
        if(n=="ActionFollowLeader"&&(solo||actor->id==leader||actor->target))return true;
        auto target=n=="ActionFollowLeader"?leader:who(0);
        if(!loc&&!get(target))return true;
        auto dest=loc?locations[target]:get(target)->pose;
        auto range=follow?(a.size()>1?std::max(1.f,a[1].f):1.5f):a.size()>2&&!loc?a[2].f:away?a.at(2).f:.08f;
        auto& p=actor->pose;float length=dist(p,dest);
        // Flee scripts test the resulting 3D GetDistanceBetween against
        // the requested range. Project onto the current walking plane and
        // stop just inside the boundary to tolerate float rounding.
        if(away){
            const float dz=p.z-dest.z;
            range=std::max(0.f,std::sqrt(std::max(0.f,range*range-dz*dz))-.005f);
        }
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
    if(n=="ActionOpenDoor"||n=="ActionCloseDoor"){
        // A trigger, terminal or door script can grant passage while
        // keeping a gate locked. Only a creature attempts the lock.
        if(auto door=get(who(0));door&&door->kind==ObjectKind::Door&&actor->kind!=ObjectKind::Creature)
            change_open_state(*this,*door,n=="ActionOpenDoor",leader);
        else open_for(who(0),actor->id,n=="ActionOpenDoor");
        return true;
    }
    if(n=="ActionInteractObject"){
        // NWScript queues use of a placeable by the issuing creature.
        // This can be part of a paused dialogue. It must neither wait
        // for player input nor open the player's loot panel for an NPC.
        auto target=get(who(0));
        if(actor->kind!=ObjectKind::Creature||actor->dying||!actor->active||
           !target||!target->active||target->kind!=ObjectKind::Placeable)return true;
        constexpr float reach=1.5f;
        float length=dist(actor->pose,target->pose);
        if(length>reach){
            if(stationary(*actor)||delay(30.f))return true;
            auto stats=magic.stats(actor->id);
            if(stats.disabled||stats.rooted)return false;
            advance(*actor,target->pose,std::min(length-reach,dt*4.3f*stats.speed));
            if(target->removed||actor->removed)return true;
            if(dist(actor->pose,target->pose)>reach+.001f)return false;
        }
        if(std::abs(actor->pose.z-target->pose.z)>3.f)return true;
        if(actor->id==leader&&!busy()&&now>=input_after){interact(target->id);return true;}
        face(actor->pose,target->pose);
        target->last_user=actor->id;
        run(target->on_used,target->id,{actor->id});
        return true;
    }
    if(n=="ActionUnlockObject"){
        auto lock=get(who(0));
        if(lock&&actor->kind!=ObjectKind::Creature&&(lock->kind==ObjectKind::Door||lock->kind==ObjectKind::Placeable)){
            if(lock->locked){
                lock->locked=false;
                run(lock->on_unlock,lock->id,{leader});
            }
        }else unlock_by(who(0),actor->id);
        return true;
    }
    if(n=="ActionLockObject"){
        if(auto e=get(who(0));e&&!e->locked&&(e->kind==ObjectKind::Door||e->kind==ObjectKind::Placeable)){
            e->last_user=actor->kind==ObjectKind::Creature?actor->id:leader;
            e->locked=true;
            run(e->on_lock,e->id,{e->last_user});
        }
        return true;
    }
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
    if(n=="ActionPickUpItem"||n=="ActionTakeItem"){transfer(who(0),actor->id,true);return true;}
    if(n=="ActionGiveItem"){transfer(who(0),who(1),true);return true;}
    if(n=="ActionSpeakString"){signal_speech(actor->id,a.at(0).s,number(1));return true;}
    if(n=="ActionSpeakStringByStrRef"||n=="ActionBarkString"){speak({},number(0));return true;}
    if(n=="ActionUseSkill"){
        auto target=get(who(1));
        if(!target)return true;
        if(number(0)==2){
            actor->stealth=!actor->stealth&&!actor->target&&
                (!party_member(actor->id)||gear.stats(*this,*actor).can_stealth);
            return true;
        }
        if(number(0)==6){unlock_by(target->id,actor->id);return true;}
        if(number(0)==1&&target->trap){
            if(number(2)==100||number(2)==102){target->trap_known=true;++model_revision;}
            else disarm(*target,*actor,number(2)==101);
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
    std::vector<Id> removals;
    for(std::size_t i=0;i<limit&&!timers.empty();++i) {
        auto task=std::move(timers.front());timers.pop_front();
        if(task.at>now){timers.push_back(std::move(task));continue;}
        try{task_step(task,dt,&removals);}catch(const std::exception& e){report(task.type+" "+e.what());}
    }
    for(auto id:removals)remove(id);
    std::vector<Id> owners;
    for(const auto& [id,q]:queues)if(!q.empty())owners.push_back(id);
    for(auto id:owners){
        // Bound the turn by the work already posted. Patrols and recurring
        // effects enqueue their next iteration from inside ActionDoCommand.
        const auto actor=get(id);
        const bool scripted=actor&&actor->kind==ObjectKind::Creature&&actor->active&&
                            !actor->dying&&!party_member(id);
        const Pose start=scripted?actor->pose:Pose{};
        const auto count=std::min<std::size_t>(queues[id].size(),32);
        for(std::size_t i=0;i<count;++i){
            if(queues[id].empty())break;
            auto task=std::move(queues[id].front());queues[id].pop_front();
            try {
                if(!task_step(task,dt)){
                    queues[id].push_front(std::move(task));break;
                }
            }catch(const std::exception& e){report(task.type+" "+e.what());}
            if(!movies.empty()||!transition.module.empty())return;
        }
        // NPCs can run into scripted trigger volumes. Dispatch after their
        // queued move is returned so a trigger can cancel or replace it.
        if(!scripted||!get(id)||actor->dying||!actor->active||party_member(id))continue;
        const auto end=actor->pose;
        const auto step=dist(start,end);
        if(step<.0001f)continue;
        const auto limit_id=next_id;
        for(auto& [tid,region]:entities){
            if(tid>=limit_id||!actor->active||actor->removed||actor->dying||
               !movies.empty()||!transition.module.empty())break;
            if(region.kind!=ObjectKind::Trigger||region.removed||!region.active||region.trap||
               !region.linked_module.empty()||(region.on_enter.empty()&&region.on_exit.empty()))continue;
            const bool before=overlaps(region,start),after=overlaps(region,end);
            if(before!=after)run(after?region.on_enter:region.on_exit,tid,{id});
            else if(!before&&step<2.f&&crossed(region,start,end)){
                run(region.on_enter,tid,{id});
                if(!region.removed&&region.active)run(region.on_exit,tid,{id});
            }
        }
    }
}
bool Campaign::unlock(Id id) {return unlock_by(id,leader);}
bool Campaign::unlock_by(Id id,Id user) {
    auto e=get(id),pc=get(user);
    if(!e||!pc||pc->kind!=ObjectKind::Creature)return false;
    if(!e->locked)return true;
    // owned() already shares the party inventory among party members.
    // An unrelated scripted actor must supply its own key and skill.
    auto key=e->key_name.empty()?0:owned(user,e->key_name);
    e->last_user=user;
    const auto security=magic.examine(*this,*pc);
    if(!key&&!e->key_required&&security.usable[6]&&can_use_tool(*this,*pc,*e)){
        if(e->kind==ObjectKind::Door)play_animation(*pc,interaction_motion::door,1,0);
        if(e->kind==ObjectKind::Placeable)play_animation(*pc,interaction_motion::container,1,0);
    }
    if(!key&&(e->key_required||!security.usable[6]||security.skills[6]+20<e->open_dc)){
        run(e->on_fail_to_open,id,{user});
        if(e->removed)return false;
        if(!e->locked)return true;
        if(user!=leader||busy()||!conversations.empty())return false;
        if(auto q=queues.find(id);q!=queues.end()&&std::any_of(q->second.begin(),q->second.end(),
           [id](const Task& t){return t.type=="ActionStartConversation"||
                ((t.type=="ActionOpenDoor"||t.type=="ActionUnlockObject")&&!t.args.empty()&&t.args[0].object==id);}))
            return false;
        notification="Locked";return false;
    }
    if(key&&e->remove_key)remove(key);
    e->locked=false;
    run(e->on_unlock,id,{user});
    return !e->removed&&!e->locked;
}
bool Campaign::open_object(Id id,bool open) {return open_for(id,leader,open);}
bool Campaign::open_for(Id id,Id user,bool open) {
    auto e=get(id);
    if(!e||e->open==open)return e!=nullptr;
    if(open&&e->locked&&!unlock_by(id,user))return false;
    if(open&&e->trap)if(auto pc=get(user))trigger_trap(*e,*pc);
    if(e->removed)return false;
    change_open_state(*this,*e,open,user);
    return !e->removed;
}
bool Campaign::interact(Id id) {
    auto e=get(id),pc=get(leader);
    if(!e||!pc||busy()||now<input_after)return false;
    face(pc->pose,e->pose);
    if(e->trap&&e->trap_known&&e->trap_disarmable)return disarm(*e,*pc,true);
    e->last_user=leader;
    switch(e->kind) {
        case ObjectKind::Door:
            if(!e->on_click.empty()){run(e->on_click,id,{leader});if(busy()||!queues[id].empty())return true;}
            if(!e->open)return open_object(id);
            if(!e->linked_module.empty()){transition={e->linked_module,e->linked_to,{}};return true;}
            // Script-opened locks can require a one-time puzzle. A second
            // interaction must not reseal the party behind the gate.
            if(e->locked)return true;
            return open_object(id,false);
        case ObjectKind::Placeable:
            if(!e->on_used.empty())run(e->on_used,id,{leader});
            // An OnUsed handler can queue the actual interaction on this
            // placeable or the player. Starting the default DLG as well
            // would reopen the computer immediately after logging out.
            if(busy()||!conversations.empty())return true;
            for(auto owner:{id,leader})if(auto q=queues.find(owner);q!=queues.end()&&
               std::any_of(q->second.begin(),q->second.end(),[](const Task& t){
                   return t.type=="ActionStartConversation";
               }))return true;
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
                  !(e.kind==ObjectKind::Trigger&&e.trap&&e.trap_known&&e.trap_disarmable) &&
                  !(e.kind==ObjectKind::Placeable && (e.usable||e.has_inventory||!e.on_used.empty())))continue;
        auto d=dist(e.pose,pc->pose);
        const float dot=(e.pose.x-pc->pose.x)*pc->pose.dir_x+(e.pose.y-pc->pose.y)*pc->pose.dir_y;
        if(dot<0&&d>.8f)continue;
        if(d<radius){radius=d;found=id;}
    }
    return found;
}
void Campaign::start_encounter(Entity& region,Entity& party_leader){
    if(!region.active||region.encounter_started||region.reset_at>now||
       (region.player_only&&!party_member(party_leader.id)))return;
    region.encounter_started=true;
    if(region.encounter_count<2147483647)++region.encounter_count;
    run(region.on_enter,region.id,{party_leader.id});
    if(!region.active||region.removed||region.choices.empty())return;
    std::vector<EncounterChoice> roster;
    for(auto& candidate:region.choices)
        if(module.has(candidate.resref,2027,db.get()))roster.push_back(candidate);
    if(roster.empty())return;
    // Use the template's recommended count and allow the authored cap to
    // absorb larger teams. A SingleSpawn row can only be drawn once.
    int limit=std::clamp(region.max_creatures,1,64);
    int count=std::clamp(region.recommended_creatures,1,limit);
    if(story.party.size()>2&&region.difficulty_index>=2&&count<limit)++count;
    const float challenge=static_cast<float>(std::max(1,party_leader.level()+region.difficulty_index-2));
    auto anchor=region.pose;
    if(!region.spawn_points.empty()){
        auto best=std::max_element(region.spawn_points.begin(),region.spawn_points.end(),
            [&](const Pose& a,const Pose& b){return dist(a,party_leader.pose)<dist(b,party_leader.pose);});
        anchor=*best;
    }
    for(int i=0;i<count&&!roster.empty();++i) {
        std::vector<double> weight;
        for(auto& choice:roster)weight.push_back(1./(1.+std::abs(choice.rating-challenge)));
        auto slot=std::discrete_distribution<std::size_t>(weight.begin(),weight.end())(rng);
        auto npc=module.spawn(ObjectKind::Creature,roster[slot].resref,db.get());
        if(roster[slot].single)roster.erase(roster.begin()+static_cast<std::ptrdiff_t>(slot));
        npc.pose=anchor;
        if(i){
            const auto angle=i*2.399963f;
            const auto radius=std::sqrt(static_cast<float>(i))*.8f;
            npc.pose.x+=std::cos(angle)*radius;npc.pose.y+=std::sin(angle)*radius;
            if(line_of_sight&&!line_of_sight(anchor,npc.pose))npc.pose=anchor;
        }
        face(npc.pose,party_leader.pose);
        auto spawned=add(std::move(npc));
        auto& actual=entities.at(spawned);
        actual.encounter=actual.spawned=true;
        actual.encounter_id=region.id;
        run(actual.on_spawn,spawned,{region.id});
    }
}
void Campaign::encounters(){
    for(auto& [id,region]:entities){
        if(region.removed||region.kind!=ObjectKind::Encounter)continue;
        if(region.reset_at>0&&region.reset_at<=now){
            region.active=true;region.reset_at=0;region.encounter_started=false;
            inside.erase(id);
        }
        if(!region.encounter_started||!region.active)continue;
        bool alive=std::any_of(entities.begin(),entities.end(),[id](const auto& pair){
            auto& e=pair.second;
            return e.encounter_id==id&&!e.dying&&!e.removed;
        });
        if(alive)continue;
        region.active=false;region.encounter_started=false;
        if(region.reset&&region.respawns!=0){
            if(region.respawns>0)--region.respawns;
            region.reset_at=now+std::max(1,region.reset_time);
        }
        run(region.on_exhausted,id,{leader});
    }
}
void Campaign::detect_traps(){
    auto pc=get(leader);
    if(!pc||pc->dying)return;
    for(auto& [id,t]:entities){
        if(!t.trap||!t.trap_detectable||t.removed||!t.active||t.trap_known||dist(pc->pose,t.pose)>10.f)continue;
        if(std::abs(t.pose.z-pc->pose.z)>3.f||(line_of_sight&&!line_of_sight(pc->pose,t.pose)))continue;
        auto equip=gear.stats(*this,*pc);
        auto effects=magic.stats(pc->id);
        int awareness=pc->skills[3]+equip.skills[3]+effects.skills[3]+
            ability_mod(static_cast<Byte>(std::clamp(pc->abilities[Wis]+equip.abilities[Wis]+effects.abilities[Wis],0,255)));
        int roll=pc->target?std::uniform_int_distribution<int>(1,20)(rng):20;
        if(roll+awareness<t.detect_dc)continue;
        t.trap_known=true;
        animate_trap(t,trap_motion::detect,now);
        auto table=db->table("traps");
        if(static_cast<unsigned>(t.trap_type)<table.rows()){
            auto ref=table.integer(t.trap_type,"trapname");
            if(ref>=0)t.name=db->text(static_cast<unsigned>(ref));
        }
        notification=t.name.empty()?"Mine detected":t.name;
        ++model_revision;
    }
}
void Campaign::trigger_trap(Entity& trap,Entity& subject){
    if(!trap.trap||trap.removed||!trap.active||trap.owner==subject.id)return;
    if(trap.kind!=ObjectKind::Trigger)trap.last_user=subject.id;
    auto table=db->table("traps");
    const bool fallback=trap.on_trap.empty()||trap.on_trap=="default";
    if(static_cast<unsigned>(trap.trap_type)<table.rows()){
        const auto& noise=table.get(trap.trap_type,"explosionsound");
        const auto& script=table.get(trap.trap_type,"trapscript");
        const bool compiled=fallback&&!script.empty()&&module.has(script,2010,db.get());
        const bool absent=fallback&&!script.empty()&&!compiled;
        if(!absent||!native_rockfall(*this,trap,table,script,noise)){
            activate_trap(*this,trap,noise);
            if(compiled)run(script,trap.id,{subject.id});
            if(absent)++missing["Trap script "+script];
        }
    }
    if(!fallback)run(trap.on_trap,trap.id,{subject.id});
    if(trap.trap_once){trap.trap=false;trap.trap_known=false;}
    ++model_revision;
}
bool Campaign::disarm(Entity& trap,Entity& subject,bool recover){
    if(!trap.trap||!trap.trap_disarmable||!trap.trap_known)return false;
    auto equip=gear.stats(*this,subject);
    auto effects=magic.stats(subject.id);
    int skill=subject.skills[1]+equip.skills[1]+effects.skills[1];
    if(skill<=0){notification="Demolitions training required";return false;}
    if(can_use_tool(*this,subject,trap))play_animation(subject,interaction_motion::mine,1,0);
    int bonus=ability_mod(static_cast<Byte>(std::clamp(subject.abilities[Int]+equip.abilities[Int]+effects.abilities[Int],0,255)));
    int roll=subject.target?std::uniform_int_distribution<int>(1,20)(rng):20;
    int check=roll+bonus+skill;
    if(check<trap.disarm_dc){
        notification="Disarm failed";
        if(check+10<trap.disarm_dc)trigger_trap(trap,subject);
        return false;
    }
    trap.trap=false;trap.trap_known=false;
    animate_trap(trap,trap_motion::deactivate,now);
    ++model_revision;
    bool recovered=false;
    if(recover&&check>=trap.disarm_dc+10){
        auto table=db->table("traps");
        if(static_cast<unsigned>(trap.trap_type)<table.rows())
            recovered=add_item(subject.id,table.get(trap.trap_type,"resref"))!=0;
    }
    notification=recovered?"Mine recovered":"Mine disarmed";
    run(trap.on_disarm,trap.id,{subject.id});
    return true;
}
void Campaign::move_to(float x,float y,float z,float yaw){
    auto pc=get(leader);if(!pc||busy())return;
    const auto previous=pc->pose;
    pc->pose={x,y,z,std::sin(yaw),std::cos(yaw),0};
    regions(&previous);
    automap.explore(*this);
}
void Campaign::regions(const Pose* previous){
    auto pc=get(leader);
    if(!pc||pc->dying||minigame_command)return;
    const auto position=pc->pose;
    const auto initial=next_id;
    for(auto& [id,e]:entities){
        if(id>=initial)break;
        if(e.kind!=ObjectKind::Trigger&&e.kind!=ObjectKind::Encounter)continue;
        if(e.removed||!e.active){inside.erase(id);continue;}
        if(e.kind==ObjectKind::Trigger&&e.trap&&e.last_user){
            // Mines laid by a character are armed against that character's
            // enemies. Check moving enemies even while the leader is still.
            auto setter=get(e.last_user);
            for(auto& [other,target]:entities){
                if(other>=initial)break;
                if(target.kind!=ObjectKind::Creature||!target.active||target.dying||target.removed||
                   other==e.last_user||!overlaps(e,target.pose))continue;
                if(reputation(setter?setter:&e,&target)>10)continue;
                trigger_trap(e,target);
                break;
            }
            if(busy())break;
            continue;
        }
        const bool entered=overlaps(e,position);
        const bool at_start=previous&&overlaps(e,*previous);
        const bool swept=previous&&!entered&&!at_start&&crossed(e,*previous,position);
        if((entered||at_start||swept)&&inside.insert(id).second) {
            // Arrival, a leader switch or a scripted jump can place the
            // player on the return portal. Arm it only after they leave.
            if(!e.linked_module.empty()&&(!previous||at_start)){
                if(!entered)inside.erase(id);
                continue;
            }
            if(e.kind==ObjectKind::Encounter)start_encounter(e,*pc);
            else {
                if(e.trap)trigger_trap(e,*pc);
                run(e.on_enter,id,{leader});
            }
            if(!busy()&&!e.linked_module.empty())transition={e.linked_module,e.linked_to,{}};
        }
        if(!busy()&&!entered&&inside.erase(id))run(e.on_exit,id,{leader});
        if(busy()||leader!=pc->id||pc->removed||pc->pose.x!=position.x||
           pc->pose.y!=position.y||pc->pose.z!=position.z)break;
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
    for(auto& [id,actor]:entities)if(actor.anim_time>0){
        actor.anim_time=std::max(0.f,actor.anim_time-dt);
        if(actor.anim_time==0&&actor.kind==ObjectKind::Trigger&&trap_motion::spent(actor.animation))
            ++model_revision;
    }
    magic.tick(*this,dt);
    // During a paused scene, scripts can send several party members past
    // a checkpoint and wait for the last one before resuming the dialogue.
    std::array<std::pair<Id,Pose>,3> staging{};
    if(talk.cursor.active&&talk.paused){
        std::size_t i=0;
        for(auto id:story.party)if(auto e=get(id);e&&i<staging.size())staging[i++]={id,e->pose};
    }
    tick_tasks(dt);process_talk();
    if(talk.cursor.active&&talk.paused&&movies.empty()&&transition.module.empty()){
        for(const auto& [member,previous]:staging){
            auto actor=get(member);
            if(!actor||!actor->active||actor->dying||!party_member(member))continue;
            const auto position=actor->pose;
            const float length=dist(previous,position);
            if(length<.001f)continue;
            const auto initial=next_id;
            for(auto& [id,trigger]:entities){
                if(id>=initial||!talk.paused||!movies.empty()||!transition.module.empty())break;
                if(trigger.kind!=ObjectKind::Trigger||!trigger.active||trigger.removed||
                   trigger.trap||!trigger.linked_module.empty())continue;
                bool before=overlaps(trigger,previous),after=overlaps(trigger,position);
                if(!before&&!after&&length<2.f&&crossed(trigger,previous,position)){
                    run(trigger.on_enter,id,{member});
                    run(trigger.on_exit,id,{member});
                }else if(before!=after){
                    if(member==leader){
                        if(after)inside.insert(id);
                        else inside.erase(id);
                    }
                    run(after?trigger.on_enter:trigger.on_exit,id,{member});
                }
            }
        }
        tick_combat(dt);return;
    }
    // Wait until control returns before treating a staged teleport as
    // arrival. During NoClicksFor a scene can still have a pending
    // module transition and the trigger belongs to the return visit.
    if(!busy()&&now>=input_after)regions();
    if(busy())return;
    const bool assess=now>=next_notice;
    if(assess) {
        next_notice=now+.5;
        encounters();
        detect_traps();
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
