// SPDX-License-Identifier: GPL-3.0-or-later
// Bind NWScript commands to the active PC module, the party and the world.
// The installed nwscript.nss supplies both the command names and signatures.
#include "campaign.hpp"
#include "ncs_util.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace k1 {
namespace {
using V=ncs::Value;
using K=ncs::Kind;
constexpr float rad=0.01745329252f;
std::string fold(std::string s) {
    for(char& c:s)if(c>='A'&&c<='Z')c=static_cast<char>(c-'A'+'a');
    return s;
}
float gap(Pose a,Pose b,bool planar=false) {
    float x=a.x-b.x,y=a.y-b.y,z=planar?0.f:a.z-b.z;
    return std::sqrt(x*x+y*y+z*z);
}
void turn(Pose& pose,float degrees) {
    pose.dir_x=std::cos(degrees*rad);pose.dir_y=std::sin(degrees*rad);
}
float heading(const Pose& p) {
    float a=std::atan2(p.dir_y,p.dir_x)/rad;
    return a<0?a+360:a;
}
int relation(int score) {
    return score<0?-1:score<=10?1:score>=90?0:2;
}
bool in_shape(int kind,float radius,const Pose& center,const ncs::Vector& from,const Pose& p) {
    if(!(radius>=0))return false;
    switch(kind) {
        case 4:return gap(center,p)<=radius;
        case 2:return std::max({std::abs(p.x-center.x),std::abs(p.y-center.y),std::abs(p.z-center.z)})<=radius;
        case 0:case 1:case 3:break;
        default:return false;
    }
    // A finite cylinder or cone has a spine from vOrigin to lTarget.
    float dx=center.x-from.x,dy=center.y-from.y,dz=center.z-from.z;
    float length2=dx*dx+dy*dy+dz*dz;
    if(length2<.000001f)return gap(center,p)<=radius;
    float t=((p.x-from.x)*dx+(p.y-from.y)*dy+(p.z-from.z)*dz)/length2;
    if(t<0 || t>1)return false;
    return gap(p,{from.x+t*dx,from.y+t*dy,from.z+t*dz})<=radius*(kind? t:1.f);
}
bool senses(int mask,int criteria) {
    switch(criteria) {
        case 0:return mask==3;
        case 1:return mask==0;
        case 2:return mask==2;
        case 3:return mask==1;
        case 4:return !(mask&2);
        case 5:return mask&2;
        case 6:return !(mask&1);
        case 7:return mask&1;
        default:return false;
    }
}
int credit(int previous,long long increment) {
    return static_cast<int>(std::clamp<long long>(previous+increment,0,std::numeric_limits<int>::max()));
}
// Destroyable creatures leave the script tag registry when their death
// animation completes. Keep their inventory reachable as loot. A script may
// opt into a persistent corpse with SetIsDestroyable(FALSE).
bool expired_creature(const Campaign& world,const Entity& e){
    return e.kind==ObjectKind::Creature&&e.dying&&e.destroyable&&
           e.anim_time<=0&&!world.party_member(e.id);
}
}
int Campaign::reputation(const Entity* source,const Entity* target) const {
    if(!source||!target||source->removed||target->removed)return -1;
    if(source==target)return 100;
    int src=source->faction,dst=target->faction;
    // The PC's faction adjustments govern the whole travelling party,
    // including target acquisition by companions and their opponents.
    const bool from_party=party_member(source->id),to_party=party_member(target->id);
    if(from_party!=to_party)if(auto pc=get(player)){
        auto it=pc->reputation.find(from_party?dst:src);
        if(it!=pc->reputation.end())return it->second;
    }
    if(auto it=target->reputation.find(src);it!=target->reputation.end())return it->second;
    // A truce is local to the surrendering creature. Recording the reverse
    // override on an enemy would also pacify every other NPC in this faction.
    if(source->surrendered)if(auto it=source->reputation.find(dst);
        it!=source->reputation.end()&&it->second==50)return 50;
    if(source->target==target->id||target->target==source->id)return 0;
    if(src==0 && dst==0)return 100;
    // The PC matrix uses target rows, faction columns, and a shared player row.
    if(!src)std::swap(src,dst);
    if(static_cast<unsigned>(src)>=factions.rows()||static_cast<unsigned>(dst)>=factions.rows())return 50;
    auto column=fold(factions.get(src,"label"));
    if(column=="glb_xor"&&!factions.has(column))column="gbl_xor";
    return factions.has(column)?factions.integer(dst,column,50):50;
}
int Campaign::perception(const Entity* from,const Entity* target) const {
    if(!from||!target||from->removed||target->removed||!from->active||!target->active||
       from->dying||target->dying||from->owner||target->owner)return 0;
    if(from==target)return 3;
    int row=from->id==player?12:11;
    if(from->id!=player && from->perception_range>=8 && from->perception_range<=13)
        row=from->perception_range;
    const float d=gap(from->pose,target->pose);
    // Without the world geometry, limit visibility to the default local radius.
    float sight=static_cast<float>(ranges.integer(row,"primaryrange",20));
    if(!line_of_sight)sight=std::min(sight,20.f);
    const float hearing=static_cast<float>(ranges.integer(row,"secondaryrange",20));
    if(d>std::max(sight,hearing))return 0;
    const bool hidden=magic.stats(target->id).invisible;
    const bool reveals=(hidden||target->stealth)&&
        (magic.stats(from->id).see_invisible||gear.stats(*this,*from).see_invisible);
    if(target->stealth&&!reveals&&from->faction!=target->faction&&d>1.5f){
        auto skill=[&](const Entity& e,int index,Ability ability){
            const auto equipment=gear.stats(*this,e);
            const auto buff=magic.stats(e.id);
            return e.skills[index]+equipment.skills[index]+buff.skills[index]+
                ability_mod(static_cast<Byte>(std::clamp(e.abilities[ability]+equipment.abilities[ability]+buff.abilities[ability],0,255)));
        };
        if(skill(*from,3,Wis)<skill(*target,2,Dex)+d*.25f)return 0;
    }
    int mask=d<=hearing?2:0;
    if(d<=sight && (!hidden||reveals)
        && (!line_of_sight||line_of_sight(from->pose,target->pose)))mask|=1;
    return mask;
}
void Campaign::flush_interface() {
    if(!interface_command)return;
    auto count=interface_queue.size();
    while(count-- && !interface_queue.empty() && interface_command) {
        auto c=std::move(interface_queue.front());interface_queue.pop_front();
        c.name=actions.at(c.id).name;
        if(!interface_command(c))++missing[std::string(c.name)];
    }
}
void Campaign::speak(std::string words,int ref) {
    if(ref>=0){
        auto sound=db->sound(static_cast<unsigned>(ref));
        if(!sound.empty()&&sound_queue.size()<64)sound_queue.push_back(std::move(sound));
        words=db->text(static_cast<unsigned>(ref));
    }
    if(!words.empty())notification=expand(words);
}
void Campaign::signal_speech(Id speaker,const std::string& words,int volume){
    auto source=get(speaker);
    if(!source||words.empty())return;
    // The Undercity cleanup script reports destroyed object tags using
    // SpeakString. Leave the event available to listeners, off the HUD.
    const bool cleanup=code=="tar_m04aa" && words.starts_with("destroying...");
    if(volume<3 && !cleanup && !words.starts_with("GEN_"))speak(words);
    const float radius=volume==1?4.f:(volume==2||volume==4)?35.f:15.f;
    std::vector<std::pair<Id,int>> receivers;
    for(auto& [id,enabled]:listening){
        if(!enabled||id==speaker)continue;
        auto e=get(id);
        if(!e||!e->active||e->dying||e->on_dialogue.empty()||gap(e->pose,source->pose)>radius)continue;
        auto found=patterns.find(id);
        if(found==patterns.end())continue;
        for(auto& [number,pattern]:found->second)if(fold(pattern)==fold(words)){
            receivers.emplace_back(id,number);
            break;
        }
    }
    // Defer by one tick to avoid recursive shouts while a listener is
    // still clearing or editing its own queue during the current event.
    for(auto [id,number]:receivers) {
        if(timers.size()>=8192)break;
        timers.push_back({id,now,"Listen",{},nullptr,{speaker,0,number}});
    }
}
void Campaign::surrender(Id id,bool retain_buffs) {
    auto who=get(id);
    if(!who||id==player||who->kind!=ObjectKind::Creature)return;
    // Scripted duels can end at blaster range. ClearAllActions may have
    // reset our target just before surrender, but last_enemy survives.
    const Id current=who->target,previous=who->last_enemy;
    for(auto& [actor,e]:entities) {
        if(e.removed||!e.active||e.kind!=ObjectKind::Creature)continue;
        const bool nearby=gap(who->pose,e.pose)<=10;
        if(!nearby&&e.target!=id&&actor!=current&&actor!=previous)continue;
        if(relation(reputation(&e,who))==1||relation(reputation(who,&e))==1)
            who->reputation[e.faction]=50;
        // Only the normal ten-metre radius interrupts unrelated orders.
        if(!nearby&&e.target!=id)continue;
        e.target=0;
        queues[actor].clear();
    }
    who->surrendered=true;
    if(!retain_buffs)magic.clear(id);
}
ncs::Value Campaign::dispatch(const ncs::Call& c) {
    const auto n=c.name;
    auto self=get(c.self);
    const auto& a=c.args;
    const auto arg=[&](std::size_t i)->const V& {return a.at(i);};
    auto obj=[&](std::size_t i){return arg(i).object;};
    auto who=[&](std::size_t i){return get(obj(i));};
    auto num=[&](std::size_t i){return arg(i).i;};
    auto str=[&](std::size_t i)->const std::string&{return arg(i).s;};
    auto s0=[&](){return fold(str(0));};
    auto done=V::zero(c.result);
    auto answer=[&](int value){return c.result==K::Void?done:V::integer(value);};
    if(!self)return done;
    if(magic.dispatch(*this,c,done))return done;
    if(n=="PlayVisualAreaEffect"){
        auto target=locations.find(obj(1));
        if(target!=locations.end()&&magic.visual_at)magic.visual_at(target->second,num(0),0.f);
        return done;
    }
    if(n=="ShipBuild")return answer(1);
    if(n=="GetCheatCode")return answer(0); // No active cheat codes.
    if(n=="GetIsLiveContentAvailable") {
        // The PC installation includes the Yavin module from content package one.
        if(num(0)!=1)return answer(0);
        std::error_code ec;
        return answer(std::filesystem::is_regular_file(db->root()/"modules"/"liv_m99aa.rim",ec));
    }
    if(n=="GetLastPazaakResult")return answer(last_pazaak);
    if(n=="GetSubScreenID")return answer(sub_screen);
    if(n=="GetSelectedPlanet")return answer(selected_planet);
    if(n=="SetPlanetAvailable" || n=="SetPlanetSelectable") {
        (n=="SetPlanetAvailable"?planet_available:planet_selectable)[num(0)]=num(1)!=0;
        return done;
    }
    if(n=="GetPlanetAvailable"||n=="GetPlanetSelectable"){
        auto& state=n=="GetPlanetAvailable"?planet_available:planet_selectable;
        auto it=state.find(num(0));
        return answer(it!=state.end()&&it->second);
    }
    if(n=="IsCreditSequenceInProgress" || n=="GetLoadFromSaveGame")
        return answer(interface_command && interface_command(c));
    if(n=="RevealMap"){
        auto point=arg(0).v;
        automap.reveal(*this,point.x,point.y,num(1));
        return done;
    }
    if(n=="StartCreditSequence" || n=="EndGame" || n=="ShowPartySelectionGUI" ||
       n=="SetDialogPlaceableCamera" || n=="SetLockOrientationInDialog" ||
       n=="SetLockHeadFollowInDialog" || n=="PlayRoomAnimation" || n=="DuplicateHeadAppearance" ||
       n=="OpenStore" || n=="PlayPazaak" || n=="ShowUpgradeScreen" || n=="ShowTutorialWindow" ||
       n=="ShowGalaxyMap" || n=="ShowLevelUpGUI" || n=="PauseGame" || n=="DoSinglePlayerAutoSave" ||
       n=="EnableVideoEffect" || n=="DisableVideoEffect" ||
       n=="SetLightsaberPowered" || n=="HoldWorldFadeInForDialog" ||
       n=="SetMusicVolume" || n=="MusicBackgroundPlay" || n=="MusicBackgroundStop" ||
       n=="MusicBattlePlay" || n=="MusicBattleStop" || n=="AmbientSoundPlay" || n=="AmbientSoundStop" ||
       n=="CancelPostDialogCharacterSwitch") {
        if(!interface_command){
            if(interface_queue.size()>=256)throw std::runtime_error("Interface queue full");
            interface_queue.push_back(c);
            interface_queue.back().name={}; // Rebuild the non-owning view when presented.
            return answer(1);
        }
        bool handled=interface_command(c);
        if(!handled)++missing[std::string(n)];
        return answer(handled);
    }
    if(n.substr(0,5)=="SWMG_" && minigame_command)return minigame_command(c);
    if(n=="SpeakString"){signal_speech(c.self,str(0),num(1));return done;}
    // Aurora's developer overlay is available to the script observer.
    // Shipping builds keep it out of player notifications and speech.
    if(n=="AurPostString")return done;
    if(n=="BarkString"){speak({},num(1));return done;}
    if(n=="PlaySound"){
        if(!str(0).empty() && sound_queue.size()<64)sound_queue.push_back(str(0));
        return done;
    }
    if(n=="DisplayFeedBackText"){
        auto table=db->table("feedbacktext");
        if(static_cast<unsigned>(num(1))<table.rows())speak({},table.integer(num(1),"strref"));
        return done;
    }
    if(n=="MusicBackgroundGetBattleTrack")return answer(module.music_battle);
    if(n=="MusicBackgroundChangeDay"||n=="MusicBackgroundChangeNight"||n=="MusicBackgroundChangeBattle"){
        if(n=="MusicBackgroundChangeDay")module.music_day=num(1);
        if(n=="MusicBackgroundChangeNight")module.music_night=num(1);
        if(n=="MusicBackgroundChangeBattle")module.music_battle=num(1);
        return done;
    }
    if(n=="SoundObjectSetVolume"){
        if(auto e=who(0))e->volume=std::clamp(num(1),0,127);
        return done;
    }
    if(n=="SoundObjectSetFixedVariance"){
        if(auto e=who(0))sound_variance[e->id]=std::clamp(arg(1).f,.01f,4.f);
        return done;
    }
    if(n=="SoundObjectGetPitchVariance"){
        auto it=sound_variance.find(obj(0));
        return V::real(it!=sound_variance.end()?it->second:1.f);
    }
    if(n=="SoundObjectStop" || n=="SoundObjectFadeAndStop"){
        if(auto e=who(0)){
            e->active=false;
            for(const auto& sound:e->sounds)
                sound_queue.erase(std::remove(sound_queue.begin(),sound_queue.end(),sound),sound_queue.end());
        }
        if(interface_command)interface_command(c);
        return done;
    }
    if(n=="GetTimeHour"||n=="GetTimeMinute"||n=="GetTimeSecond"||n=="GetTimeMillisecond") {
        // An Odyssey hour contains Mod_MinPerHour real minutes. Race scripts
        // reconstruct elapsed real time using that same shortened hour.
        auto minutes=std::clamp(module.minutes_per_hour,1u,60u);
        auto ms=static_cast<unsigned>(std::fmod(now*1000.,1440000.*minutes));
        return answer(static_cast<int>(n=="GetTimeHour"?ms/60000/minutes:n=="GetTimeMinute"?(ms/60000)%minutes:
                                       n=="GetTimeSecond"?(ms/1000)%60:ms%1000));
    }
    if(n=="AssignCommand"||n=="DelayCommand"||n=="ActionDoCommand") {
        if(!c.action)throw std::runtime_error("Missing script continuation");
        if(n=="AssignCommand") {
            if(get(obj(0)))execute(running,obj(0),context,c.action);
        } else if(n=="DelayCommand"){
            if(timers.size()>=8192)throw std::runtime_error("Script timer limit");
            timers.push_back({c.self,now+std::max(0.f,arg(0).f),running,{},c.action,context});
        } else schedule(c);
        return done;
    }
    if(n=="ExecuteScript"){
        auto nested=context;nested.var=num(2);
        run(str(0),obj(1),nested);return done;
    }
    if(n=="GetRunScriptVar")return answer(context.var);
    if(n=="GetSubRace")return answer(who(0)?who(0)->subrace:0);
    if(n=="GetIsEncounterCreature")return answer(who(0)&&who(0)->encounter);
    if(n=="SetIsDestroyable"){
        self->destroyable=num(0)!=0;self->raiseable=num(1)!=0;self->selectable_dead=num(2)!=0;return done;
    }
    if(n=="SetReturnStrref"){
        can_return=num(0)!=0;return_string=num(1);return_query=num(2);return done;
    }
    if(n=="PlayRumblePattern"){rumble=num(0);return answer(1);}
    if(n=="StopRumblePattern"){rumble=-2;return answer(1);}
    if(n=="SetButtonMashCheck"){button_mash_check=num(0);return done;}
    if(n=="GetButtonMashCheck")return answer(button_mash_check);
    if(n=="SoundObjectPlay"){
        if(auto e=who(0)){
            e->active=true;
            if(!e->sounds.empty()&&sound_queue.size()<64)sound_queue.push_back(e->sounds.front());
        }
        return done;
    }
    if(n=="SetGlobalFadeIn"||n=="SetGlobalFadeOut"){
        Fade f{now+arg(0).f,arg(1).f,arg(2).f,arg(3).f,arg(4).f,n=="SetGlobalFadeOut"};
        // A skipped line can advance the scene ahead of a scheduled blackout.
        // Replace the timeline from the newly requested start, leaving any
        // preceding fade visible until the update takes effect.
        while(!fades.empty()&&fades.back().at>=f.at)fades.pop_back();
        if(fades.size()<64)fades.push_back(f);
        return done;
    }
    if(n=="GetIsConversationActive")return answer(talk.cursor.active);
    if(n=="GetFactionEqual")return answer(who(0)&&who(1)&&who(0)->faction==who(1)->faction);
    if(n=="GetAppearanceType")return answer(who(0)?who(0)->appearance:0);
    if(n=="GetCreatureSize"){
        auto e=who(0);if(!e)return answer(0);
        auto t=db->table("appearance");
        return answer(static_cast<unsigned>(e->appearance)<t.rows()?t.integer(e->appearance,"sizecategory",3):3);
    }
    if(n=="GetFirstObjectInShape"||n=="GetNextObjectInShape"){
        if(n=="GetFirstObjectInShape"){
            shape.clear();shape_index=0;
            auto loc=locations.find(obj(2));
            if(loc==locations.end())return V::obj(0);
            const auto& center=loc->second;
            // Spell cylinders and spell cones originate at the caster. The
            // ordinary cone instead uses the script's explicit origin vector.
            auto from=arg(5).v;
            if(num(0)==0||num(0)==3)from={self->pose.x,self->pose.y,self->pose.z};
            for(auto& [id,e]:entities){
                if(e.removed||e.owner||!e.active||id==area||id==module_id||!(static_cast<int>(e.kind)&num(4)))continue;
                if(self->kind==ObjectKind::Trigger&&self->trap&&party_member(self->last_user)&&party_member(id))continue;
                if(!in_shape(num(0),arg(1).f,center,from,e.pose))continue;
                if(num(3)&&line_of_sight&&!line_of_sight(self->pose,e.pose))continue;
                shape.push_back(id);
            }
        }
        while(shape_index<shape.size()){
            Id id=shape[shape_index++];
            if(get(id))return V::obj(id);
        }
        return V::obj(0);
    }
    if(n=="GetFirstObjectInArea"||n=="GetNextObjectInArea"||
       n=="GetFirstInPersistentObject"||n=="GetNextInPersistentObject"){
        bool persistent_zone=n.find("Persistent")!=n.npos;
        auto container=persistent_zone?who(0):get(area);
        if(!container)return V::obj(0);
        auto& cursor=spatial_cursor[{c.self,container->id}];
        if(n.substr(0,8)=="GetFirst")cursor=0;
        for(auto it=entities.upper_bound(cursor);it!=entities.end();++it) {
            auto& [id,e]=*it;
            if(id==area||id==module_id||e.removed||e.owner||!e.active||!(static_cast<int>(e.kind)&num(1)))continue;
            if(persistent_zone && !container->contains(e.pose.x,e.pose.y))continue;
            cursor=id;
            return V::obj(id);
        }
        cursor=std::numeric_limits<Id>::max();
        return V::obj(0);
    }
    if(n=="GetCurrentAction")return answer(current_action(obj(0)));
    if(n=="GetAttemptedMovementTarget"){
        auto q=queues.find(c.self);
        if(q!=queues.end()&&!q->second.empty()){
            auto& t=q->second.front();
            if(t.type=="ActionFollowLeader")return V::obj(leader);
            if(!t.args.empty()&&t.args.front().kind==K::Object&&
               (t.type.find("Move")!=t.type.npos||t.type.find("Follow")!=t.type.npos))
                return V::obj(t.args.front().object);
        }
        return V::obj(0);
    }
    if(n=="ClearAllActions"){queues[c.self].clear();self->target=0;return done;}
    // NWScript 514 asks specifically about player orders. An NPC's
    // pathfinding or scripted actions cannot represent controller input.
    if(n=="GetUserActionsPending")return answer(party_member(c.self)&&interface_command&&interface_command(c));
    if(n=="GetCommandable")return answer(who(0)&&who(0)->commandable);
    if(n=="SetCommandable"){if(auto e=who(1))e->commandable=num(0)!=0;return done;}
    if(n=="GetFirstPC")return V::obj(main_pc());
    if(n=="GetNextPC")return V::obj(0);
    if(n=="GetPCSpeaker")return V::obj(leader);
    if(n=="GetPartyMemberCount")return answer(static_cast<int>(story.party.size()));
    if(n=="GetPartyMemberByIndex"){
        auto index=static_cast<std::size_t>(num(0));
        if(index>=story.party.size())return V::obj(0);
        // The party list is persistent, but the script API always enumerates
        // the controlled actor first, even after a controller switch.
        if(!index)return V::obj(leader);
        for(auto member:story.party)if(member!=leader&&!--index)return V::obj(member);
        return V::obj(0);
    }
    if(n=="GetIsPC")return answer(obj(0)==main_pc()||obj(0)==leader);
    if(n=="IsObjectPartyMember")return answer(party_member(obj(0)));
    if(n=="IsNPCPartyMember")return answer(party_member(story.available[num(0)]));
    if(n=="IsAvailableCreature")return answer(get(story.available[num(0)])!=nullptr);
    if(n=="SetNPCSelectability"){story.selectable[num(0)]=num(1)!=0;return done;}
    if(n=="GetNPCSelectability")return answer(!story.selectable.count(num(0))||story.selectable.at(num(0)));
    if(n=="AddAvailableNPCByObject"||n=="SetAvailableNPCId"){
        if(auto e=who(1)){
            growth.recruit(*this,*e);
            story.available[num(0)]=obj(1);
        }
        return answer(who(1)!=nullptr);
    }
    if(n=="AddAvailableNPCByTemplate") {
        if(auto it=story.available.find(num(0));it!=story.available.end()&&get(it->second))return answer(0);
        if(!module.has(str(1),2027,db.get()))return answer(0);
        auto actor=module.spawn(ObjectKind::Creature,str(1),db.get());
        actor.active=false;
        auto id=add(std::move(actor));
        growth.recruit(*this,entities.at(id));
        story.available[num(0)]=id;
        return answer(1);
    }
    if(n=="SpawnAvailableNPC"){
        auto it=story.available.find(num(0));
        auto e=it==story.available.end()?nullptr:get(it->second);
        if(!e||!locations.count(obj(1)))return V::obj(0);
        e->staged_area.clear();
        e->active=true;e->pose=locations.at(obj(1));e->slot=num(0);++model_revision;
        if(!e->spawned){e->spawned=true;run(e->on_spawn,e->id);}
        return V::obj(e->id);
    }
    if(n=="SaveNPCState"){
        // Party records hold the live Entity, so equipment and stats are already shared.
        for(auto id:story.party)if(auto e=get(id);e&&id!=player&&e->slot==num(0))story.available[num(0)]=id;
        return done;
    }
    if(n=="AddToParty"||n=="RemoveFromParty"){
        auto e=who(0);
        if(!e||e->kind!=ObjectKind::Creature||e->id==main_pc())return done;
        auto& ids=story.party;
        if(n=="RemoveFromParty"){
            stash(*this,e->id);
            e->staged_area.clear();
            ids.erase(std::remove(ids.begin(),ids.end(),e->id),ids.end());
            if(leader==e->id)leader=main_pc();
        }else if(!party_member(e->id)&&party_member(obj(1))&&ids.size()<3){
            growth.recruit(*this,*e);
            e->staged_area.clear();
            ids.push_back(e->id);
            e->active=true;e->faction=0;
        }
        ++model_revision;
        return done;
    }
    if(n=="AddPartyMember"){
        Id id=obj(1);int slot=num(0);
        if(!id&&story.available.count(slot))id=story.available[slot];
        auto e=get(id);if(!e)return answer(0);
        if(!party_member(id)){
            if(story.party.size()>=3)return answer(0);
            growth.recruit(*this,*e);
            story.party.push_back(id);
        }
        if(!e->active)e->pose=entities.at(leader).pose;
        e->staged_area.clear();
        e->active=true;e->faction=0;e->slot=slot;
        story.available[slot]=id;++model_revision;
        return answer(1);
    }
    if(n=="RemovePartyMember"||n=="RemoveAvailableNPC"){
        auto it=story.available.find(num(0));
        if(it==story.available.end()||it->second==main_pc())return answer(0);
        if(n=="RemovePartyMember"&&!party_member(it->second))return answer(0);
        Id id=it->second;if(leader==id)leader=main_pc();
        if(auto e=get(id))e->staged_area.clear();
        stash(*this,id);
        auto& ids=story.party;ids.erase(std::remove(ids.begin(),ids.end(),id),ids.end());
        if(n=="RemoveAvailableNPC")story.available.erase(it);
        else if(auto e=get(id)){
            // A companion can leave the party midway through its scripted
            // performance. Keep the on-stage actor and all queued commands
            // available to the dialogue. Area setup dismisses crew off stage.
            if(!talk.cursor.active&&id!=c.self&&(c.self==area||c.self==module_id)){
                e->active=false;
                e->target=0;
                queues.erase(id);
                ++model_revision;
            }
        }
        return answer(1);
    }
    if(n=="SwitchPlayerCharacter"){
        // A rescue scene can make a stored companion the protagonist,
        // including their equipment, scripts and persistent object ID.
        const auto slot=num(0);
        const auto it=story.available.find(slot);
        auto next=get(slot==-1?player:it==story.available.end()?0:it->second);
        if(!next||next->kind!=ObjectKind::Creature||next->dying)return answer(0);
        if(next->id==main_pc()){leader=next->id;return answer(1);}
        auto current=get(main_pc());
        if(!current)return answer(0);
        const auto position=current->pose;
        const auto previous=story.party;
        for(auto id:previous)if(id!=next->id)if(auto e=get(id)){
            // A returning rescuer keeps equipped gear. New loose items
            // rejoin the shared inventory, including quest items.
            if(id!=player){
                const auto items=e->inventory;
                for(auto item:items)if(auto held=get(item);held&&!held->equipped)
                    transfer(item,player,true);
            }
            e->active=false;
            e->staged_area.clear();
            e->target=0;
            queues.erase(id);
        }
        if(slot!=-1){
            growth.recruit(*this,*next);
            next->slot=slot;
        }
        next->pose=position;
        next->staged_area.clear();
        next->active=true;next->faction=0;next->target=0;
        story.party={next->id};
        leader=next->id;restore_leader=focus=loot=0;
        inside.clear();++model_revision;
        return answer(1);
    }
    if(n=="SetPartyLeader"){
        const auto id=num(0)==-1?main_pc():story.available[num(0)];
        if(!party_member(id))return answer(0);
        leader=id;return answer(1);
    }
    if(n=="GetArea")return V::obj(who(0)?area:0);
    if(n=="GetModule")return V::obj(module_id);
    if(n=="GetModuleName"||n=="GetModuleFileName")return V::string(code);
    if(n=="GetEnteringObject"||n=="GetExitingObject"||n=="GetClickingObject"||
       n=="GetLastUsedBy"||n=="GetLastOpenedBy"||n=="GetLastClosedBy"||n=="GetLastSpeaker"||
       n=="GetLastUnlockedBy"||n=="GetLastLockedBy"||n=="GetLastDisturbed"||n=="GetLastUsedByObject")
        return V::obj(context.who?context.who:self->last_user);
    if(n=="GetModuleItemAcquired"||n=="GetModuleItemLost"||n=="GetItemActivated")return V::obj(context.item);
    if(n=="GetModuleItemAcquiredFrom"||n=="GetModuleItemLostBy"||n=="GetItemActivator")return V::obj(context.who);
    if(n=="GetIsObjectValid")return answer(who(0)!=nullptr);
    if(n=="GetObjectType")return answer(who(0)?static_cast<int>(who(0)->kind):0);
    if(n=="GetObjectByTag"){
        const auto tag=s0();
        int nth=num(1);
        // Opening scenes use the first empty tag to approach the protagonist.
        // Keep the internal "Player" alias for explicit dialogue references.
        if(tag.empty())return V::obj(nth==0?main_pc():0);
        if(nth>=0)for(auto& [id,e]:entities){
            if(e.removed||(!e.active&&e.kind==ObjectKind::Creature)||expired_creature(*this,e))continue;
            if(fold(e.tag)==tag&&nth--==0)return V::obj(id);
        }
        return V::obj(0);
    }
    if(n=="GetWaypointByTag")return V::obj(find(str(0),0,static_cast<int>(ObjectKind::Waypoint)));
    if(n=="GetTag"||n=="GetName"||n=="GetResRef") {
        auto e=who(0);if(!e)return V::string("");
        return V::string(n=="GetTag"?e->tag:n=="GetName"?e->name:e->resref);
    }
    if(n=="GetGender")return answer(who(0)?who(0)->gender:2);
    if(n=="GetRacialType")return answer(who(0)?who(0)->race:0);
    if(n=="GetHitDice")return answer(who(0)?who(0)->level():0);
    if(n=="GetClassByPosition"||n=="GetLevelByPosition"||n=="GetLevelByClass"){
        auto e=who(1);int index=num(0);
        if(n!="GetLevelByClass"){
            if(!e||index<=0||static_cast<std::size_t>(index)>e->classes.size())
                return answer(n=="GetClassByPosition"?255:0);
            auto& entry=e->classes[index-1];
            return answer(n=="GetClassByPosition"?entry.id:entry.level);
        }
        if(e)for(const auto& cls:e->classes)if(cls.id==index)return answer(cls.level);
        return answer(0);
    }
    if(n=="GetGoodEvilValue"||n=="GetAlignmentGoodEvil"){
        auto e=who(0);
        if(!e||e->kind!=ObjectKind::Creature)return answer(-1);
        return answer(n=="GetGoodEvilValue"?e->alignment:e->alignment>69?2:e->alignment<31?3:1);
    }
    if(n=="AdjustAlignment"){
        auto e=who(0);
        if(e&&e->kind==ObjectKind::Creature){
            int delta=std::clamp(num(2),0,100);
            if(num(1)==1)delta=std::clamp(50-e->alignment,-delta,delta);
            else if(num(1)==3)delta=-delta;
            else if(num(1)!=2)return done;
            e->alignment=std::clamp(e->alignment+delta,0,100);
        }
        return done;
    }
    if(n=="GetCurrentStealthXP")return answer(stealth_xp);
    if(n=="GetMaxStealthXP")return answer(stealth_max);
    if(n=="GetStealthXPEnabled")return answer(stealth_enabled);
    if(n=="GetStealthXPDecrement")return answer(stealth_decrement);
    if(n=="SetMaxStealthXP"){stealth_max=std::max(0,num(0));stealth_xp=stealth_max;return done;}
    if(n=="SetCurrentStealthXP"){stealth_xp=std::max(0,num(0));return done;}
    if(n=="SetStealthXPEnabled"){stealth_enabled=num(0)!=0;return done;}
    if(n=="SetStealthXPDecrement"){stealth_decrement=std::max(0,num(0));return done;}
    if(n=="AwardStealthXP"){
        if(auto e=who(0);e&&stealth_enabled){
            if(e->id==main_pc())growth.grant_xp(*this,stealth_xp);
            else e->xp=credit(e->xp,stealth_xp);
            stealth_xp=0;
        }
        return done;
    }
    if(n=="GetXP")return answer(who(0)?who(0)->xp:0);
    if(n=="GetJournalQuestExperience")return answer(growth.quest_xp(str(0)));
    if(n=="GivePlotXP"){growth.grant_xp(*this,growth.plot_xp(str(0),num(1)));return done;}
    if(n=="AddMultiClass"){
        if(auto actor=who(1))growth.grant_jedi(*this,*actor,num(0));
        return done;
    }
    if(n=="SetXP"||n=="GiveXPToCreature"){
        if(n=="GiveXPToCreature"&&obj(0)==main_pc()&&num(1)>0)growth.grant_xp(*this,num(1));
        else if(auto e=who(0))e->xp=static_cast<int>(std::clamp<long long>((n=="SetXP"?0LL:e->xp)+static_cast<long long>(num(1)),0,2147483647));
        return done;
    }
    if(n=="GetGlobalNumber")return answer(story.numbers[s0()]);
    if(n=="GetGlobalBoolean")return answer(story.flags[s0()]);
    if(n=="GetGlobalString")return V::string(story.strings[s0()]);
    if(n=="SetGlobalNumber"){story.numbers[s0()]=num(1);return done;}
    if(n=="SetGlobalBoolean"){story.flags[s0()]=num(1)!=0;return done;}
    if(n=="SetGlobalString"){story.strings[s0()]=str(1);return done;}
    if(n=="SetLocalNumber"||n=="SetLocalBoolean"||n=="GetLocalNumber"||n=="GetLocalBoolean"){
        auto e=who(0);
        if(!e)return done;
        auto& var=n.find("Boolean")!=std::string_view::npos?e->flags:e->numbers;
        if(n[0]=='G')return answer(var[num(1)]);
        var[num(1)]=n=="SetLocalBoolean"?static_cast<int>(num(2)!=0):num(2);return done;
    }
    if(n=="GetJournalEntry")return answer(story.quests[s0()]);
    if(n=="AddJournalQuestEntry"){add_quest(str(0),num(1),num(2)!=0);return done;}
    if(n=="RemoveJournalQuestEntry"){story.quests.erase(s0());return done;}
    if(n=="SetCustomToken"){story.strings["custom"+std::to_string(num(0))]=str(1);return done;}
    if(n=="GetListenPatternNumber")return answer(context.number);
    if(n=="GetIsListening")return answer(listening.count(obj(0))&&listening.at(obj(0)));
    if(n=="ResetDialogState"){
        if(!talk.cursor.active){talk={};conversations.clear();}
        return done;
    }
    if(n=="BeginConversation"){
        auto partner=who(1);
        if(!partner)partner=get(context.who);
        if(!partner)partner=get(leader);
        Id owner=party_member(c.self)&&partner?partner->id:c.self;
        const auto& ref=str(0).empty()?get(owner)->conversation:str(0);
        if(ref.empty()||talk.cursor.active)return answer(0);
        start_talk(owner,ref);return answer(1);
    }
    if(n=="GetUserDefinedEventNumber")return answer(context.number);
    if(n=="EventUserDefined"){auto i=next_handle++;events[i]=num(0);return V::handle(K::Event,i);}
    if(n=="SignalEvent") {
        // The AI forwards OnDialogue and OnPerception to the creature's own
        // user script. The speaker or perceived actor survives that handoff.
        // Cross-object signals instead originate from the sending object.
        if(auto e=who(0)){
            const Id source=e==self&&context.who?context.who:self->id;
            run(e->on_user,e->id,{source,0,events[obj(1)]});
        }
        return done;
    }
    if(n=="GetIsInConversation")return answer(talk.cursor.active&&(obj(0)==talk.owner||party_member(obj(0))));
    if(n=="ActionPauseConversation"){talk.paused=true;return done;}
    if(n=="ActionResumeConversation"){
        // A speaker can pause, run to the PC, and resume in one script.
        // Keep that approach ahead of the next line and its door actions.
        auto q=queues.find(c.self);
        const auto* prior=q==queues.end()||q->second.empty()?nullptr:&q->second.back();
        const bool approach=prior && prior->type=="ActionMoveToObject" && !prior->args.empty() &&
                            prior->args.front().object==main_pc();
        if(talk.paused && prior && prior->at==now &&
           (prior->type=="ActionWait"||prior->type=="ActionInteractObject"||approach)){
            schedule(c);
            q->second.back().event.who=talk.owner;
        }else talk.paused=false;
        return done;
    }
    if(n=="GetSoloMode")return answer(solo);
    if(n=="SetSoloMode"){solo=num(0)!=0;return done;}
    if(n=="GetPlayerRestrictMode")return answer(restricted);
    if(n=="SetPlayerRestrictMode"){restricted=num(0)!=0;return done;}
    if(n=="GetAreaUnescapable")return answer(module.unescapable);
    if(n=="SetAreaUnescapable"){module.unescapable=num(0)!=0;return done;}
    if(n=="NoClicksFor"){input_after=now+arg(0).f;return done;}
    if(n=="PlayMovie"){if(!str(0).empty())movies.push_back(str(0));return done;}
    if(n=="QueueMovie"){if(!str(0).empty())queued_movies.push_back(str(0));return done;}
    if(n=="PlayMovieQueue"){for(auto& m:queued_movies)movies.push_back(m);queued_movies.clear();return done;}
    if(n=="StartNewModule"){
        transition={s0(),str(1),{}};
        for(std::size_t i=2;i<a.size();++i)if(!str(i).empty())transition.movies.push_back(str(i));
        return done;
    }
    if(n=="CreateItemOnObject")return V::obj(add_item(obj(1),s0(),num(2)));
    if(n=="GetItemPossessedBy")return V::obj(owned(obj(0),str(1)));
    if(n=="GetItemInSlot") {
        if(auto e=who(1);e&&num(0)>=0&&num(0)<31)for(auto id:e->inventory)
            if(auto it=get(id);it&&it->equipped==(1u<<num(0)))return V::obj(id);
        return V::obj(0);
    }
    if(n=="GetFirstItemInInventory"||n=="GetNextItemInInventory"){
        auto e=who(0);if(!e)return V::obj(0);
        auto& index=iterators[e->id];if(n=="GetFirstItemInInventory")index=0;
        // Natural weapons and hides belong to the creature. Keep them
        // accessible via GetItemInSlot, out of scripted inventory transfers.
        while(index<e->inventory.size()){
            auto item=get(e->inventory[index++]);
            if(item&&item->equipped<0x4000)return V::obj(item->id);
        }
        return V::obj(0);
    }
    if(n=="GetItemStackSize"||n=="GetNumStackedItems")return answer(who(0)?who(0)->item.stack:0);
    if(n=="SetItemStackSize"){if(auto e=who(0))e->item.stack=std::max(0,num(1));return done;}
    if(n=="GetBaseItemType")return answer(who(0)?who(0)->item.base_item:-1);
    if(n=="GetItemPossessor")return V::obj(who(0)?who(0)->owner:0);
    if(n=="GetHasInventory")return answer(who(0)&&(who(0)->has_inventory||who(0)->kind==ObjectKind::Creature));
    if(n=="GetInventoryDisturbItem")return V::obj(context.item);
    if(n=="GetInventoryDisturbType")return answer(context.number);
    if(n=="GiveItem"){transfer(obj(0),obj(1),true);return done;}
    if(n=="CreateItemOnFloor"){
        if(!module.has(str(0),2025,db.get())||!locations.count(obj(1)))return V::obj(0);
        auto item=module.item(str(0),db.get());
        ObjectSpawn e;e.kind=ObjectKind::Item;e.resref=item.resref;e.tag=item.tag;e.local_name=item.local_name;
        e.name_ref=item.name_ref;e.plot=item.plot;e.pose=locations.at(obj(1));
        return V::obj(add(std::move(e)));
    }
    if(n=="SetItemNonEquippable"){
        if(auto e=who(0))e->non_equippable=num(1)!=0;
        return done;
    }
    if(n=="ChangeItemCost"){
        const auto tag=s0();
        auto factor=arg(1).f;
        if(factor>=0 && std::isfinite(factor))for(auto& [id,item]:entities) {
            if(item.removed||item.kind!=ObjectKind::Item||(fold(item.tag)!=tag&&fold(item.resref)!=tag))continue;
            item.item.cost=static_cast<int>(std::clamp(item.item.cost*static_cast<double>(factor),0.0,2147483647.0));
        }
        return done;
    }
    if(n=="GetGold"||n=="GiveGoldToCreature"||n=="TakeGoldFromCreature"){
        auto purse=[&](Id id){return get(party_member(id)?player:id);};
        auto owner=purse(obj(n=="TakeGoldFromCreature"?1:0));
        if(!owner)return done;
        if(n=="GetGold")return answer(owner->credits);
        if(n=="GiveGoldToCreature")owner->credits=credit(owner->credits,std::max(0,num(1)));
        else {
            auto amount=std::max(0,std::min(owner->credits,num(0)));
            owner->credits-=amount;
            if(!num(2)){
                auto dest=purse(c.self);
                if(dest)dest->credits=credit(dest->credits,amount);
            }
        }
        return done;
    }
    if(n=="SetMapPinEnabled"){if(auto e=who(0))e->map_note_enabled=num(1)!=0;return done;}
    if(n=="SetEncounterActive"){if(auto e=who(1))e->active=num(0)!=0;return done;}
    if(n=="GetEncounterActive")return answer(who(0)&&who(0)->active);
    if(n=="GetEncounterDifficulty")return answer(who(0)?who(0)->difficulty_index:0);
    if(n=="SetEncounterDifficulty"){if(auto e=who(1))e->difficulty_index=std::clamp(num(0),0,4);return done;}
    if(n=="GetEncounterSpawnsMax")return answer(who(0)?who(0)->respawns:0);
    if(n=="SetEncounterSpawnsMax"){if(auto e=who(1))e->respawns=std::max(-1,num(0));return done;}
    if(n=="GetEncounterSpawnsCurrent")return answer(who(0)?who(0)->encounter_count:0);
    if(n=="SetEncounterSpawnsCurrent"){if(auto e=who(1))e->encounter_count=std::max(0,num(0));return done;}
    if(n=="GetTrapDetectable")return answer(who(0)&&who(0)->trap&&who(0)->trap_detectable);
    if(n=="GetTrapDisarmable")return answer(who(0)&&who(0)->trap&&who(0)->trap_disarmable);
    if(n=="GetTrapFlagged"||n=="GetTrapDetectedBy")return answer(who(0)&&who(0)->trap_known);
    if(n=="GetTrapKeyTag")return V::string(who(0)?who(0)->key_name:"");
    if(n=="GetTrapCreator"){
        auto trap=who(0);
        return V::obj(trap?(trap->kind==ObjectKind::Trigger?trap->last_user:trap->owner):0);
    }
    if(n=="SetTrapDetectedBy"){
        auto e=who(0);if(!e||!e->trap||!who(1))return answer(0);
        e->trap_known=true;++model_revision;return answer(1);
    }
    if(n=="GetTrapBaseType")return answer(who(0)?who(0)->trap_type:-1);
    if(n=="GetTrapOneShot")return answer(who(0)&&who(0)->trap_once);
    if(n=="GetTrapDisarmDC")return answer(who(0)?who(0)->disarm_dc:0);
    if(n=="GetTrapDetectDC")return answer(who(0)?who(0)->detect_dc:0);
    if(n=="SetTrapDisabled"){if(auto e=who(0)){e->trap=false;++model_revision;}return done;}
    if(n=="YavinHackCloseDoor"){if(auto e=who(0);e&&e->kind==ObjectKind::Door)e->open=false;return done;}
    if(n=="GetIsDoorActionPossible"||n=="DoDoorAction"){
        auto e=who(0);
        if(!e||e->kind!=ObjectKind::Door)return answer(0);
        bool possible=num(1)==0?!e->locked&&!e->open:num(1)==1?e->locked:num(1)==2?!e->plot:num(1)==3||num(1)==4;
        if(n=="GetIsDoorActionPossible")return answer(possible);
        const Id user=self->kind==ObjectKind::Creature?c.self:leader;
        if(num(1)==0)open_for(e->id,user);
        if(num(1)==1)unlock_by(e->id,user);
        if(num(1)==2&&possible)attack(c.self,e->id);
        if(num(1)==4)run(e->on_click,e->id,{c.self});
        return done;
    }
    if(n=="GetIsOpen")return answer(who(0)&&who(0)->open);
    if(n=="GetLocked")return answer(who(0)&&who(0)->locked);
    if(n=="SetLocked"){if(auto e=who(0))e->locked=num(1)!=0;return done;}
    if(n=="SetPlotFlag"){if(auto e=who(0))e->plot=num(1)!=0;return done;}
    if(n=="GetPlotFlag")return answer(who(0)&&who(0)->plot);
    if(n=="SetMinOneHP"){if(auto e=who(0))e->min_one_hp=num(1)!=0;return done;}
    if(n=="SetMaxHitPoints"){if(auto e=who(0)){e->max_hp=std::max(1,num(1));e->hp=std::min(e->max_hp,e->hp);}return done;}
    if(n=="GetMinOneHP")return answer(who(0)&&who(0)->min_one_hp);
    if(n=="GetCurrentHitPoints")return answer(who(0)?who(0)->hp:0);
    if(n=="GetMaxHitPoints")return answer(who(0)?std::max(1,who(0)->max_hp):0);
    if(n=="GetIsDead")return answer(!who(0)||(who(0)->dying&&!party_member(obj(0))));
    if(n=="GetIsInCombat")return answer(who(0)&&who(0)->target);
    if(n=="GetReputation"||n=="GetFactionAverageReputation")return answer(reputation(who(0),who(1)));
    if(n=="GetIsEnemy"||n=="GetIsFriend"||n=="GetIsNeutral"){
        int attitude=relation(reputation(who(1),who(0)));
        return answer(attitude==(n=="GetIsEnemy"?1:n=="GetIsFriend"?0:2));
    }
    if(n=="AdjustReputation"){
        auto target=who(0),source=who(1);
        if(target&&source) {
            int score=std::clamp(reputation(source,target)+std::clamp(num(2),-100,100),0,100);
            target->reputation[source->faction]=score;
            if(score>10)for(auto& [id,e]:entities){
                if(!e.target)continue;
                const bool shared=target->id==main_pc();
                if(e.faction==source->faction&&(e.target==target->id||(shared&&party_member(e.target))))
                    e.target=0;
                else if(id==target->id||(shared&&party_member(id))){
                    if(auto opponent=get(e.target);opponent&&opponent->faction==source->faction)e.target=0;
                }
            }
        }
        return done;
    }
    if(n=="GetObjectSeen"||n=="GetObjectHeard")
        return answer((perception(who(1),who(0))&(n=="GetObjectSeen"?1:2))!=0);
    if(n=="GetLastPerceived")return V::obj(context.who);
    if(n=="GetBlockingDoor"||n=="GetBlockingCreature"||n=="GetFoundEnemyCreature"){
        auto obstacle=get(context.who);
        if(!obstacle)return V::obj(0);
        if(n=="GetBlockingDoor")return V::obj(obstacle->kind==ObjectKind::Door?obstacle->id:0);
        if(obstacle->kind!=ObjectKind::Creature)return V::obj(0);
        if(n=="GetFoundEnemyCreature"&&relation(reputation(who(0),obstacle))!=1)return V::obj(0);
        return V::obj(obstacle->id);
    }
    if(n=="GetLastPerceptionSeen")return answer((context.number&1)!=0);
    if(n=="GetLastPerceptionHeard")return answer((context.number&2)!=0);
    if(n=="GetLastPerceptionVanished")return answer((context.number&4)!=0);
    if(n=="GetLastPerceptionInaudible")return answer((context.number&8)!=0);
    if(n=="GetIsDebilitated")return answer(magic.stats(obj(0)).disabled);
    if(n=="GetCreatureMovmentType")return answer(who(0)&&who(0)->kind==ObjectKind::Creature?who(0)->walk_rate:1);
    if(n=="GetLastKiller")return V::obj(self->killed_by);
    if(n=="GetLastDamager")return V::obj(self->last_damager);
    if(n=="GetTotalDamageDealt")return answer(self->last_damage);
    if(n=="GetDamageDealtByType")return answer((self->last_damage_type&num(0))?self->last_damage:0);
    if(n=="GetLastPlayerDied")return V::obj(get(main_pc())&&get(main_pc())->dying?main_pc():0);
    if(n=="GetLastAttackAction")return answer(who(0)?who(0)->last_attack_action:0);
    if(n=="GetLastAttackResult")return answer(who(0)?who(0)->last_attack_result:0);
    if(n=="GetAttackTarget")return V::obj(who(0)?who(0)->target:0);
    if(n=="GetAttemptedAttackTarget")return V::obj(self->target);
    if(n=="GetLastAttacker"||n=="GetLastHostileActor"||n=="GetLastHostileTarget"){
        auto source=who(0);
        if(!source)return V::obj(0);
        auto other=get(source->last_enemy);
        // A damage handler can cancel combat and then query who hit it.
        // The damage event survives clearing the active hostile actor.
        if(n=="GetLastAttacker"&&!source->last_enemy)other=get(source->last_damager);
        if(n=="GetLastHostileActor"){
            // Splash damage can record the victim or a friendly party member
            // as the damager. Keep that history for damage callbacks. Treating
            // it as an enemy also prevents the stock AI from opening dialogue.
            if(!other||other==source||other->dying||!other->active||
               other->kind!=ObjectKind::Creature)return V::obj(0);
            // Surrender, changing factions and adjusting reputation can all
            // leave a former opponent in the area. Respect the truce only
            // after both have disengaged, preserving GetLastAttacker.
            if(party_member(source->id)&&!source->target&&!other->target&&
               relation(reputation(source,other))!=1&&
               relation(reputation(other,source))!=1)return V::obj(0);
        }
        return V::obj(other?other->id:0);
    }
    if(n=="GetStandardFaction")return answer(who(0)?who(0)->faction:-1);
    if(n=="SurrenderToEnemies"||n=="SurrenderRetainBuffs"){
        surrender(c.self,n=="SurrenderRetainBuffs");return done;
    }
    if(n=="ChangeToStandardFaction"||n=="ChangeFactionByFaction"||n=="SurrenderByFaction") {
        std::set<Id> changed;
        auto change=[&](Entity& e) {
            e.reputation.clear();
            e.surrendered=false;
            e.faction=num(1);
            if(n=="SurrenderByFaction"){queues[e.id].clear();e.target=0;}
            changed.insert(e.id);
        };
        if(n=="ChangeToStandardFaction"){if(auto e=who(0))change(*e);}
        else for(auto& [id,e]:entities)
            if(!e.removed&&e.active&&e.kind==ObjectKind::Creature&&e.faction==num(0))change(e);
        if(changed.empty())return done;
        // An active target on either side counts as hostile. Detach both
        // orders before evaluating the changed factions, or two combatants
        // can permanently keep one another hostile after a scripted truce.
        std::vector<std::pair<Id,Id>> orders;
        for(auto& [id,e]:entities)if(e.target&&(changed.count(id)||changed.count(e.target))){
            orders.emplace_back(id,e.target);
            e.target=0;
        }
        std::erase_if(orders,[&](const auto& order){
            return relation(reputation(get(order.first),get(order.second)))!=1;
        });
        for(const auto& [id,target]:orders)entities.at(id).target=target;
        return done;
    }
    if(n=="CancelCombat"){
        // The dialogue AI checks the speaker's last hostile actor before
        // accepting conversation, even after the actor becomes neutral.
        if(auto e=who(0))e->last_enemy=e->target=0;
        return done;
    }
    if(n=="SetPartyAIStyle"){party_ai=num(0);return done;}
    if(n=="SetNPCAIStyle"){if(auto e=who(0))e->ai=num(1);return done;}
    if(n=="GetPartyAIStyle")return answer(party_ai);
    if(n=="GetNPCAIStyle")return answer(who(0)?who(0)->ai:0);
    if(n=="SetListening"){listening[obj(0)]=num(1)!=0;return done;}
    if(n=="SetListenPattern"){patterns[obj(0)][num(2)]=str(1);return done;}
    if(n=="GetPosition"){
        auto e=who(0);return e?V::vector(e->pose.x,e->pose.y,e->pose.z):done;
    }
    if(n=="GetFacing")return V::real(who(0)?heading(who(0)->pose):0);
    if(n=="SetFacing"){turn(self->pose,arg(0).f);return done;}
    if(n=="SetFacingPoint"){
        auto p=arg(0).v;turn(self->pose,std::atan2(p.y-self->pose.y,p.x-self->pose.x)/rad);return done;
    }
    if(n=="Location"||n=="GetLocation"||n=="GetGlobalLocation"){
        Pose p;
        if(n=="Location"){
            auto v=arg(0).v;p.x=v.x;p.y=v.y;p.z=v.z;turn(p,arg(1).f);
        }else if(n=="GetLocation"){if(auto e=who(0))p=e->pose;else return done;}
        else p=story.locations[s0()];
        auto id=next_handle++;locations[id]=p;return V::handle(K::Location,id);
    }
    if(n=="SetGlobalLocation"){story.locations[s0()]=locations[obj(1)];return done;}
    if(n=="GetPositionFromLocation"){auto p=locations[obj(0)];return V::vector(p.x,p.y,p.z);}
    if(n=="GetFacingFromLocation")return V::real(heading(locations[obj(0)]));
    if(n=="GetDistanceBetween"||n=="GetDistanceBetween2D")
        return V::real(!who(0)||!who(1)?-1.f:gap(who(0)->pose,who(1)->pose,n.back()=='D'));
    if(n=="GetDistanceBetweenLocations"||n=="GetDistanceBetweenLocations2D")
        return V::real(gap(locations[obj(0)],locations[obj(1)],n.back()=='D'));
    if(n=="GetDistanceToObject"||n=="GetDistanceToObject2D")
        return V::real(!who(0)?-1.f:gap(self->pose,who(0)->pose,n.back()=='D'));
    if(n=="GetNearestObject"||n=="GetNearestObjectByTag"||n=="GetNearestObjectToLocation"||
       n=="GetNearestCreature"||n=="GetNearestCreatureToLocation"){
        bool creatures=n.find("Creature")!=n.npos;
        bool loc=n.find("Location")!=n.npos;
        bool by_tag=n=="GetNearestObjectByTag";
        const auto ix=creatures?2:1;
        auto from=loc?nullptr:who(ix);
        if(!from&&!loc)return V::obj(0);
        auto origin=loc?locations[obj(ix)]:from->pose;
        int mask=creatures?1:by_tag?-1:num(0);
        // GN_CommonAI enumerates neutral threats to decide whether to
        // flee. Its loop never advances past a hostile faction outside
        // 20 m. Limit only this commoner query to its decision radius.
        const auto common=self->flags.find(60);
        const bool flee_scan=creatures&&!loc&&from==self&&num(0)==3&&num(1)==2&&
            common!=self->flags.end()&&common->second&&
            (a.size()<=4||num(4)<0)&&(a.size()<=6||num(6)<0);
        bool include_dead=false;
        if(creatures)for(auto k:{0,4,6})
            if(k+1<static_cast<int>(a.size())&&num(k)==4&&!num(k+1))include_dead=true;
        std::vector<std::pair<float,Id>> matches;
        for(auto& [id,e]:entities) {
            if(e.removed||!e.active||e.owner||&e==from||id==module_id||id==area||!(mask&static_cast<int>(e.kind)))continue;
            if(by_tag&&(expired_creature(*this,e)||fold(e.tag)!=s0()))continue;
            if(creatures) {
                // Hostile searches must stop counting defeated guards. A
                // script may still explicitly request nonliving creatures.
                if(e.dying&&!include_dead)continue;
                bool matched=true;
                for(auto k:{0,4,6})if(k+1<static_cast<int>(a.size())) {
                    int t=num(k),v=num(k+1);
                    if(t==0 && e.race!=v)matched=false;
                    if(t==1 && ((v!=0)!=(id==main_pc()||id==leader)))matched=false;
                    if(t==2 && std::none_of(e.classes.begin(),e.classes.end(),[&](const auto& cls){return cls.id==v;}))matched=false;
                    if(t==3 && relation(reputation(from?from:self,&e))!=v)matched=false;
                    if(t==4 && e.dying==(v!=0))matched=false;
                    if(t==5||t==6){
                        const bool active=magic.has_spell(id,v);
                        if(active!=(t==5))matched=false;
                    }
                    if(t==7&&!senses(perception(from?from:self,&e),v))matched=false;
                    if(!matched)break;
                }
                if(!matched)continue;
            }
            const auto distance=gap(origin,e.pose);
            if(flee_scan&&distance>20.f)continue;
            matches.emplace_back(distance,id);
        }
        std::sort(matches.begin(),matches.end());
        int nth=num(ix+1);
        return V::obj(nth>0&&nth<=static_cast<int>(matches.size())?matches[nth-1].second:0);
    }
    if(n=="CreateObject"){
        auto where=locations.find(obj(2));
        if(!obj(2)||where==locations.end())return V::obj(0);
        auto e=module.script_spawn(static_cast<ObjectKind>(num(0)),str(1),db.get());
        if(!e){++missing["Object template "+str(1)];return V::obj(0);}
        e->pose=where->second;
        auto id=add(std::move(*e));auto& created=entities.at(id);
        created.spawned=true;run(created.on_spawn,id);return V::obj(id);
    }
    if(n=="DestroyObject"){
        if(arg(1).f>0)timers.push_back({obj(0),now+arg(1).f,"DestroyObject",{},nullptr,context});
        else remove(obj(0));
        return done;
    }
    if(n=="JumpToObject"){if(auto e=who(0))self->pose=e->pose;return done;}
    if(n=="JumpToLocation"){self->pose=locations[obj(0)];return done;}
    if(n=="PlayAnimation"){play_animation(*self,num(0),arg(1).f,arg(2).f);return done;}
    if(n=="CutsceneAttack"){schedule(c);return done;}
    if(n.substr(0,6)=="Action"){schedule(c);return done;}
    if(ncs::utility(c,done,rng,*db,module.minutes_per_hour))return done;
    ++missing[std::string(n)];
    return V::zero(c.result);
}
}
