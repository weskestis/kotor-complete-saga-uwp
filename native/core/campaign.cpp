// SPDX-License-Identifier: GPL-3.0-or-later
#include "campaign.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace k1 {
namespace {
std::string key(std::string x) {
    for(auto& c:x) if(c>='A'&&c<='Z') c=static_cast<char>(c-'A'+'a');
    return x;
}
std::string title(const Resources& db,const ObjectSpawn& o) {
    auto name=o.local_name;
    if(name.empty()&&o.name_ref!=0xffffffffu) name=db.text(o.name_ref);
    if(o.last_name_ref!=0xffffffffu) {
        auto last=db.text(o.last_name_ref);
        if(!last.empty()) name+=(name.empty()?"":" ")+last;
    }
    return name;
}
}
int Entity::level() const {
    int n=0;
    for(auto& c:classes)n+=c.level;
    return n;
}
Campaign::Campaign(std::shared_ptr<const Resources> source, Module first,const Character& hero,
                   const Start& origin,std::string name,int appearance)
    :db(std::move(source)),actions(*db),module(std::move(first)),code("end_m01aa") {
    // A turret's creature template can use a normal walking rate while
    // its appearance explicitly defines a fixed base. This lookup is
    // independent of the save and any visual-only disguise.
    auto models=db->table("appearance");
    for(std::size_t i=0;i<models.rows();++i)
        if(key(models.get(i,"moverate"))=="nomove")fixed_appearances.insert(static_cast<int>(i));
    auto& pc=entities[player];
    pc.id=player;pc.name=std::move(name);pc.gender=origin.gender;pc.tag="Player";
    pc.appearance=appearance;pc.race=hero.race;
    for(std::size_t i=0;i<hero.count;++i)
        pc.classes.push_back({hero.classes[i].profession,hero.classes[i].level,{}});
    std::copy(hero.current.begin(),hero.current.end(),pc.abilities.begin());
    std::copy_n(hero.ranks.begin(),std::min(pc.skills.size(),hero.ranks.size()),pc.skills.begin());
    auto classes=db->table("classes");
    pc.base_hp=classes.integer(origin.profession,"hitdie",8);
    pc.max_hp=pc.hp=std::max(1,pc.base_hp+hero.modifier(Con));
    pc.pose=module.entry;
    grant_class_feats(*db,pc);
    story.party={player};
    populate();
}
void Campaign::populate() {
    // AREA and MODULE use the same two handles in every scene. Restore
    // their scene-local flags before any arrival or heartbeat scripts run.
    auto saved=persistent.find(code);
    const bool first=saved==persistent.end();
    if(!first){
        entities.merge(saved->second);
        persistent.erase(saved);
    }
    auto& mod=entities[module_id];
    mod.id=module_id;mod.tag=code;mod.kind=static_cast<ObjectKind>(16);
    auto& a=entities[area];
    a.id=area;a.kind=static_cast<ObjectKind>(16);a.tag=module.tag;
    a.on_enter=module.on_enter;a.on_exit=module.on_exit;a.on_heartbeat=module.on_heartbeat;
    a.on_user=module.on_user;
    if(first)for(auto& def:module.objects)add(def);
    ++model_revision;
}
Entity* Campaign::get(Id id) {
    auto i=entities.find(id);
    return i==entities.end()||i->second.removed?nullptr:&i->second;
}
const Entity* Campaign::get(Id id) const {
    auto i=entities.find(id);
    return i==entities.end()||i->second.removed?nullptr:&i->second;
}
Id Campaign::find(const std::string& tag,int nth,int mask) const {
    if(tag.empty()||nth<0)return 0;
    auto name=key(tag);
    // Stored crew are addressable by NPC slot, but do not exist in this scene.
    // A staged copy with the same tag must receive the scene's script calls.
    for(auto& [id,e]:entities) {
        if(e.removed || (!e.active && e.kind==ObjectKind::Creature))continue;
        if((static_cast<int>(e.kind)&mask) && key(e.tag)==name && nth--==0)return id;
    }
    return 0;
}
bool Campaign::party_member(Id id) const {
    return std::find(story.party.begin(),story.party.end(),id)!=story.party.end();
}
std::string Campaign::expand(const std::string& s) const {
    auto& pc=entities.at(main_pc());
    std::string out;
    for(std::size_t i=0;i<s.size();) {
        if(s[i]=='<'){
            auto end=s.find('>',i);
            if(end!=std::string::npos && end-i<64) {
                auto var=key(s.substr(i+1,end-i-1));
                if(var=="fullname"||var=="firstname"||var=="lastname") out+=pc.name;
                else if(var=="he/she")out+=pc.gender?"she":"he";
                else if(var=="his/her")out+=pc.gender?"her":"his";
                else if(var=="him/her")out+=pc.gender?"her":"him";
                else if(auto it=story.strings.find(var);it!=story.strings.end())out+=it->second;
                else {out+=s[i++];continue;}
                i=end+1;continue;
            }
        }
        if(s[i]=='{') {
            auto end=s.find('}',i);
            if(end!=std::string::npos){i=end+1;continue;}
        }
        out+=s[i++];
    }
    return out;
}
bool Campaign::deposit(Id item,Id destination) {
    auto src=get(item),dest=get(destination);
    if(!src||!dest||src->kind!=ObjectKind::Item||dest->kind!=ObjectKind::Placeable||
       !dest->has_inventory||!party_member(src->owner)||src->equipped||
       src->plot||src->item.plot||src->item.stack<=0)return false;
    if(src->item.stack>1){
        auto holder=get(src->owner);
        if(!holder||!next_id||entities.size()>=65536)return false;
        auto copy=*src;
        item=next_id++;
        copy.id=item;copy.item.stack=1;
        entities.emplace(item,std::move(copy));
        holder->inventory.push_back(item);
        --src->item.stack;
    }
    transfer(item,destination);
    // The receiving script may immediately consume the item.
    return !get(item)||get(item)->owner==destination;
}
Id Campaign::add(ObjectSpawn src) {
    if(entities.size()>=65536||!next_id) throw std::runtime_error("Area object limit");
    const Id id=next_id++;
    auto& e=entities[id];
    static_cast<ObjectSpawn&>(e)=std::move(src);
    e.id=id;
    if(e.kind==ObjectKind::Item)e.item=module.item(e.resref,db.get());
    e.open=e.kind==ObjectKind::Door && (e.animation_state==1||e.animation_state==2);
    if(e.kind==ObjectKind::Placeable)e.open=e.animation_state==1;
    e.name=title(*db,e);
    e.max_hp=std::max(e.max_hp,e.hp);
    for(auto& item:e.items) {
        if(item.resref.empty())continue;
        if(module.has(item.resref,2025,db.get())) {
            if(auto obj=get(add_item(id,item.resref,0,item.slot))){obj->drop=item.drop;obj->infinite=item.infinite;}
        }
    }
    ++model_revision;
    return id;
}
void Campaign::begin() {
    if(began)return;
    began=true;
    const bool first=story.visited.insert(code).second;
    next_heartbeat=now+6;
    const auto initial=next_id;
    run(module.on_load,module_id,{main_pc()});
    if(first)run(module.on_start,module_id,{main_pc()});
    // Scene handles are sparse after a long campaign. Process the original
    // actors in ID order, skipping anything spawned by an earlier callback.
    for(auto it=entities.upper_bound(module_id);it!=entities.end()&&it->first<initial;++it){
        auto& actor=it->second;
        if(actor.removed||actor.spawned)continue;
        actor.spawned=true;
        run(actor.on_spawn,it->first);
    }
    run(module.on_client_enter,module_id,{main_pc()});
    // The whole party arrives together. Area scripts compare the arriving
    // player with GetFirstPC(), even when a companion crossed the exit.
    // Movement triggers still report the actor who stepped into them.
    run(module.on_enter,area,{main_pc()});
    automap.explore(*this);
    tick_tasks(0);
    process_talk();
}
void Campaign::enter_module(Module next,std::string name,std::string waypoint) {
    if(name.empty())throw std::invalid_argument("Missing destination module");
    run(module.on_exit,area,{leader});
    run(module.on_client_leave,module_id,{main_pc()});
    auto destination=key(std::move(name));
    std::set<Id> keep(story.party.begin(),story.party.end());
    keep.insert(player);
    for(auto& [slot,id]:story.available){
        keep.insert(id);
        // Preserve a non-party cameo across a cutaway to a stunt module.
        // The actor remains stored by slot while outside its staged area.
        auto e=get(id);
        if(!e||id==player)continue;
        if(party_member(id)){e->staged_area.clear();continue;}
        if(e->active)e->staged_area=code;
        e->active=e->staged_area==destination;
        if(e->active)e->staged_area.clear();
        e->target=e->last_enemy=0;
    }
    for(auto id:keep)if(auto e=get(id))keep.insert(e->inventory.begin(),e->inventory.end());
    auto& cache=persistent[code];
    for(auto it=entities.begin();it!=entities.end();) {
        if(keep.count(it->first)){++it;continue;}
        // Removal invalidates a handle without reusing it. After the scene
        // exits no script can still be using its backing record. Keep the ID
        // retired and omit its data from the cache, including listen patterns.
        if(it->second.removed){
            listening.erase(it->first);
            patterns.erase(it->first);
        }else if(it->first==module_id||it->first==area||it->second.owner!=area){
            cache.emplace(it->first,std::move(it->second));
        }
        it=entities.erase(it);
    }
    queues.clear();timers.clear();inside.clear();iterators.clear();conversations.clear();
    perceived.clear();spatial_cursor.clear();next_notice=0;minigame_command={};line_of_sight={};navigate={};sound_variance.clear();attack_event={};
    talk={};loot=focus=restore_leader=0;transition={};
    // The race and turret scripts fade to black before loading the area
    // where the conversation resumes. Discard the departing scene's cues.
    // A new area can override the short fade in from its own entry script.
    Fade arrival{};
    for(const auto& f:fades)if(f.at<=now)arrival=f;
    fades.clear();
    if(arrival.fade_out&&arrival.at+arrival.seconds<=now)
        fades.push_back({now,.35f,arrival.r,arrival.g,arrival.b,false});
    code=std::move(destination);module=std::move(next);
    const bool returning=persistent.contains(code);
    populate();
    Pose pose=module.entry;
    if(auto e=get(find(waypoint)))pose=e->pose;
    for(auto id:story.party)if(auto e=get(id)){e->pose=pose;e->target=0;}
    // All party members arrive at the same waypoint. Retire cached pursuit
    // beyond both sight and hearing before entry scripts issue new orders.
    // World geometry is not bound yet, so use the full authored ranges.
    if(returning)for(auto& [id,e]:entities){
        if(e.kind!=ObjectKind::Creature||!e.active||e.dying||e.removed||
           !e.target||party_member(id)||!party_member(e.target))continue;
        const int row=e.perception_range>=8&&e.perception_range<=13?e.perception_range:11;
        const int radius=std::max(ranges.integer(row,"primaryrange",20),ranges.integer(row,"secondaryrange",20));
        if(std::hypot(e.pose.x-pose.x,e.pose.y-pose.y,e.pose.z-pose.z)<=radius)continue;
        if(auto other=get(e.target);other&&other->last_enemy==id)other->last_enemy=0;
        if(party_member(e.last_enemy))e.last_enemy=0;
        e.target=0;
    }
    began=false;begin();
}
void Campaign::report(const std::string& error) {
    if(faults.size()>=1024)return;
    auto& diag=faults[running+" "+error];
    diag.script=running;diag.error=error;++diag.count;
}
int Campaign::run(const std::string& script,Id self,EventInfo event) {
    if(script.empty()||script=="****"||script=="0")return 0;
    return execute(script,self,event);
}
int Campaign::execute(std::string script,Id self,EventInfo event,ncs::Continuation resume,
                      std::vector<Id>* timer_removals) {
    if(!get(self))return 0;
    if(depth>=24){report("Nested script limit");return 0;}
    const auto prior=context;
    auto before=std::move(running);
    context=event;running=std::move(script);++depth;++scripts_run;
    int answer=0;
    bool retire_self=false;
    std::vector<Id> removals;
    try {
        auto handler=[&](const ncs::Call& cmd){
            ++commands_run;
            if(observer)observer(running,cmd);
            if(cmd.name=="DestroyObject"&&cmd.args.size()>1&&cmd.args[1].f<=0){
                const auto id=cmd.args[0].object;
                // Owners can still issue commands after destroying themselves.
                if(id==self){
                    retire_self=true;
                    return ncs::Value::zero(cmd.result);
                }
                // Stock cleanup scripts enumerate a tag by increasing index
                // while destroying the matches. Keep scene objects in the tag
                // index until this script or batch of delayed calls returns.
                // Equipment and party replacements must be visible immediately.
                auto obj=get(id);
                if(obj&&id>module_id&&obj->kind!=ObjectKind::Item&&!party_member(id)&&
                   std::none_of(story.available.begin(),story.available.end(),
                                [id](const auto& entry){return entry.second==id;})){
                    (timer_removals?*timer_removals:removals).push_back(id);
                    return ncs::Value::zero(cmd.result);
                }
            }
            return dispatch(cmd);
        };
        auto result=resume?vm.resume(resume,self,handler):vm.run_cached(module.read(running,2010,db.get()),self,handler);
        answer=result.value.i;
    } catch(const std::exception& e) { report(e.what()); }
    --depth;running=std::move(before);context=prior;
    for(auto id:removals)remove(id);
    if(retire_self)remove(self);
    return answer;
}
void Campaign::add_quest(const std::string& category,int value,bool force) {
    if(category.empty())return;
    auto& stage=story.quests[key(category)];
    if(stage!=value&&(force||stage<value)){
        stage=value;
        growth.grant_xp(*this,growth.quest_xp(category,value));
    }
}
Id Campaign::dialog_actor(const std::string& name) const {
    const auto tag=key(name);
    if(tag=="player")return main_pc();
    if(tag=="owner")return talk.owner;
    return find(tag);
}
DialogCallbacks Campaign::callbacks() {
    return {
        [this](const std::string& pred){
            // Companion conversations can reference a condition defined only
            // on the ship. Off ship that branch is unavailable.
            return pred.empty()||(module.has(pred,2010,db.get())&&run(pred,talk.owner,{leader})!=0);
        },
        [this](const std::string& action){run(action,talk.owner,{leader});},
        [this](const DialogNode& n){
            if(!n.quest.empty())add_quest(n.quest,n.quest_entry);
            growth.grant_dialog_xp(*this,n);
        },
        [this](const std::string& tag){
            return get(dialog_actor(tag))!=nullptr;
        }
    };
}
void Campaign::present() {
    ++talk.revision;talk.selected=0;talk.responses.clear();talk.caption.clear();talk.voice.clear();
    if(!talk.cursor.active) {
        talk.paused=false;
        if(auto prior=get(restore_leader);prior&&prior->active&&!prior->dying&&
           party_member(prior->id)&&leader==main_pc())leader=prior->id;
        restore_leader=0;
        if(auto e=get(talk.owner))run(e->on_end_dialogue,e->id,{leader});
        return;
    }
    const auto& entry=talk.line();
    const auto who=talk.cursor.answering() ? (entry.text.empty()?talk.speaker:main_pc()) :
                   entry.speaker.empty()?talk.owner:dialog_actor(entry.speaker);
    talk.speaker=who;
    auto e=get(who);
    talk.by=e?expand(e->name):entry.speaker;
    talk.caption=expand(entry.text);
    talk.voice=entry.sound.empty()?entry.voice:entry.sound;
    if(talk.voice.empty() && entry.text_ref!=0xffffffffu)talk.voice=db->sound(entry.text_ref);
    for(auto i:talk.cursor.replies)talk.responses.push_back(expand(talk.data.replies.at(i).text));
}
void Campaign::start_talk(Id owner,std::string ref) {
    auto e=get(owner);
    if(!e)return;
    if(ref.empty())ref=e->conversation;
    if(ref.empty()||ref=="****")return;
    if(conversations.size()<128)conversations.emplace_back(owner,std::move(ref));
    if(!depth)process_talk();
}
void Campaign::process_talk() {
    if(talk.cursor.active||conversations.empty()||!movies.empty())return;
    auto pending=std::move(conversations.front());conversations.pop_front();
    auto actor=get(pending.first);
    if(!actor)return;
    try {
        auto dialog=load_dialog(module,*db,pending.second);
        if(!actor->party_interact&&leader!=main_pc()&&get(main_pc())&&!get(main_pc())->dying){
            restore_leader=leader;
            leader=main_pc();
        }
        talk.data=std::move(dialog);talk.owner=actor->id;talk.paused=false;
        talk.cursor={};
        // An entry script can cut to black until the dialogue camera
        // takes over (for example, on returning from a swoop run). A
        // later scripted cue always takes precedence over this reveal.
        if(!fades.empty()&&fades.back().fade_out&&fades.back().seconds==0&&fades.back().at<=now){
            const auto last=fades.back();
            fades.clear();
            fades.push_back({now,.35f,last.r,last.g,last.b,false});
        }
        talk.cursor.start(talk.data,callbacks());
        present();
    } catch (const std::exception& e) {
        if(restore_leader){leader=restore_leader;restore_leader=0;}
        report(pending.second+" "+e.what());talk.cursor.active=false;
    }
}
void Campaign::reply(std::size_t choice) {
    if(!talk.cursor.active || talk.paused || choice>=std::max<std::size_t>(1,talk.cursor.replies.size()))return;
    talk.cursor.advance(talk.data,choice,callbacks(),stage_replies);
    present();
    tick_tasks(0);process_talk();
}
}
