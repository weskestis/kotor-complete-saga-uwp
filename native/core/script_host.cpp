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
bool hostile(int f) {return f==1||f==3||f==6||f==11||f==13;}
bool enemy(const Entity* x,const Entity* y) {
    if(!x||!y||x==y)return false;
    if(x->last_enemy==y->id||y->last_enemy==x->id)return true;
    if(x->faction==y->faction)return false;
    return (hostile(x->faction)&&y->faction!=5)||(hostile(y->faction)&&x->faction!=5);
}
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
    if(n=="SoundObjectPlay"){
        if(auto e=who(0);e&&!e->sounds.empty()&&sound_queue.size()<64)sound_queue.push_back(e->sounds.front());
        return done;
    }
    if(n=="SetGlobalFadeIn"||n=="SetGlobalFadeOut"){
        Fade f{now+arg(0).f,arg(1).f,arg(2).f,arg(3).f,arg(4).f,n=="SetGlobalFadeOut"};
        if(fades.size()<64)fades.insert(std::upper_bound(fades.begin(),fades.end(),f.at,[](double at,const Fade& b){return at<b.at;}),f);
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
            const auto pose=locations[obj(2)];
            for(auto& [id,e]:entities)
                if(!e.removed&&!e.owner&&e.active&&(static_cast<int>(e.kind)&num(4))&&
                    gap(e.pose,pose,true)<=arg(1).f)shape.push_back(id);
        }
        return V::obj(shape_index<shape.size()?shape[shape_index++]:0);
    }
    if(n=="ClearAllActions"){queues[c.self].clear();self->target=0;return done;}
    if(n=="GetUserActionsPending")return answer(!queues[c.self].empty());
    if(n=="GetCommandable")return answer(who(0)&&who(0)->commandable);
    if(n=="SetCommandable"){if(auto e=who(1))e->commandable=num(0)!=0;return done;}
    if(n=="GetFirstPC")return V::obj(player);
    if(n=="GetNextPC")return V::obj(0);
    if(n=="GetPCSpeaker")return V::obj(leader);
    if(n=="GetPartyMemberCount")return answer(static_cast<int>(story.party.size()));
    if(n=="GetPartyMemberByIndex"){
        auto index=static_cast<std::size_t>(num(0));
        return V::obj(index<story.party.size()?story.party[index]:0);
    }
    if(n=="GetIsPC")return answer(obj(0)==player);
    if(n=="IsObjectPartyMember")return answer(party_member(obj(0)));
    if(n=="IsNPCPartyMember")return answer(party_member(story.available[num(0)]));
    if(n=="IsAvailableCreature")return answer(get(story.available[num(0)])!=nullptr);
    if(n=="SetNPCSelectability"){story.selectable[num(0)]=num(1)!=0;return done;}
    if(n=="GetNPCSelectability")return answer(!story.selectable.count(num(0))||story.selectable.at(num(0)));
    if(n=="AddAvailableNPCByObject"||n=="SetAvailableNPCId"){
        if(who(1))story.available[num(0)]=obj(1);
        return answer(who(1)!=nullptr);
    }
    if(n=="AddAvailableNPCByTemplate") {
        if(!module.has(str(1),2027,db.get()))return answer(0);
        auto actor=module.spawn(ObjectKind::Creature,str(1),db.get());
        actor.active=false;story.available[num(0)]=add(std::move(actor));return answer(1);
    }
    if(n=="AddPartyMember"){
        Id id=obj(1);int slot=num(0);
        if(!id&&story.available.count(slot))id=story.available[slot];
        auto e=get(id);if(!e)return answer(0);
        if(!party_member(id)){
            if(story.party.size()>=3)return answer(0);
            story.party.push_back(id);
        }
        if(!e->active)e->pose=entities.at(leader).pose;
        e->active=true;e->faction=0;e->slot=slot;
        story.available[slot]=id;++model_revision;
        return answer(1);
    }
    if(n=="RemovePartyMember"||n=="RemoveAvailableNPC"){
        auto it=story.available.find(num(0));
        if(it==story.available.end()||it->second==player)return answer(0);
        Id id=it->second;if(leader==id)leader=player;
        auto& ids=story.party;ids.erase(std::remove(ids.begin(),ids.end(),id),ids.end());
        if(n=="RemoveAvailableNPC")story.available.erase(it);
        return answer(1);
    }
    if(n=="SwitchPlayerCharacter"||n=="SetPartyLeader"){
        const auto id=num(0)==-1?player:story.available[num(0)];
        if(!party_member(id))return answer(0);
        leader=id;return answer(1);
    }
    if(n=="GetArea")return V::obj(who(0)?area:0);
    if(n=="GetModule")return V::obj(module_id);
    if(n=="GetModuleName")return V::string(code);
    if(n=="GetEnteringObject"||n=="GetExitingObject"||n=="GetClickingObject"||
       n=="GetLastUsedBy"||n=="GetLastOpenedBy"||n=="GetLastClosedBy"||n=="GetLastSpeaker"||
       n=="GetLastUnlockedBy"||n=="GetLastLockedBy"||n=="GetLastDisturbed"||n=="GetLastUsedByObject")
        return V::obj(context.who?context.who:self->last_user);
    if(n=="GetModuleItemAcquired"||n=="GetModuleItemLost"||n=="GetItemActivated")return V::obj(context.item);
    if(n=="GetModuleItemAcquiredFrom"||n=="GetModuleItemLostBy"||n=="GetItemActivator")return V::obj(context.who);
    if(n=="GetIsObjectValid")return answer(who(0)!=nullptr);
    if(n=="GetObjectType")return answer(who(0)?static_cast<int>(who(0)->kind):0);
    if(n=="GetObjectByTag")return V::obj(find(str(0),num(1)));
    if(n=="GetWaypointByTag")return V::obj(find(str(0),0,static_cast<int>(ObjectKind::Waypoint)));
    if(n=="GetTag"||n=="GetName"||n=="GetResRef") {
        auto e=who(0);if(!e)return V::string("");
        return V::string(n=="GetTag"?e->tag:n=="GetName"?e->name:e->resref);
    }
    if(n=="GetGender")return answer(who(0)?who(0)->gender:2);
    if(n=="GetRacialType")return answer(who(0)?who(0)->race:0);
    if(n=="GetHitDice")return answer(who(0)?who(0)->level():0);
    if(n=="GetClassByPosition"||n=="GetLevelByClass"){
        auto e=who(1);int index=num(0);
        if(n=="GetClassByPosition")return answer(e&&index>0&&static_cast<size_t>(index)<=e->classes.size()?e->classes[index-1].id:255);
        if(e)for(const auto& cls:e->classes)if(cls.id==index)return answer(cls.level);
        return answer(0);
    }
    if(n=="GetSkillRank"||n=="GetHasSkill") {
        auto e=who(1);int sk=num(0);
        int value=e&&sk>=0&&sk<8?e->skills[sk]:0;
        return answer(n=="GetSkillRank"?value:value>0);
    }
    if(n=="GetHasFeat"||n=="GetHasSpell") {
        auto e=who(1);if(!e)return answer(0);
        auto has=[&](const auto& list){return std::find(list.begin(),list.end(),num(0))!=list.end();};
        if(n=="GetHasFeat")return answer(has(e->feats));
        for(auto& cls:e->classes)if(has(cls.powers))return answer(1);
        return answer(has(e->special_powers));
    }
    if(n=="GetAbilityScore")return answer(who(0)&&num(1)>=0&&num(1)<6?who(0)->abilities[num(1)]:0);
    if(n=="GetXP")return answer(who(0)?who(0)->xp:0);
    if(n=="SetXP"||n=="GiveXPToCreature"){
        if(auto e=who(0))e->xp=static_cast<int>(std::clamp<long long>((n=="SetXP"?0LL:e->xp)+static_cast<long long>(num(1)),0,2147483647));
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
    if(n=="GetUserDefinedEventNumber")return answer(context.number);
    if(n=="EventUserDefined"){auto i=next_handle++;events[i]=num(0);return V::handle(K::Event,i);}
    if(n=="SignalEvent") {
        if(auto e=who(0))run(e->on_user,e->id,{self->id,0,events[obj(1)]});
        return done;
    }
    if(n=="GetIsInConversation")return answer(talk.cursor.active&&(obj(0)==talk.owner||party_member(obj(0))));
    if(n=="ActionPauseConversation"){talk.paused=true;return done;}
    if(n=="ActionResumeConversation"){talk.paused=false;return done;}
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
        return V::obj(index<e->inventory.size()?e->inventory[index++]:0);
    }
    if(n=="GetItemStackSize")return answer(who(0)?who(0)->item.stack:0);
    if(n=="SetItemStackSize"){if(auto e=who(0))e->item.stack=std::max(0,num(1));return done;}
    if(n=="GetBaseItemType")return answer(who(0)?who(0)->item.base_item:-1);
    if(n=="GetGold")return answer(who(0)?who(0)->credits:0);
    if(n=="GetIsOpen")return answer(who(0)&&who(0)->open);
    if(n=="GetLocked")return answer(who(0)&&who(0)->locked);
    if(n=="SetLocked"){if(auto e=who(0))e->locked=num(1)!=0;return done;}
    if(n=="SetPlotFlag"){if(auto e=who(0))e->plot=num(1)!=0;return done;}
    if(n=="GetPlotFlag")return answer(who(0)&&who(0)->plot);
    if(n=="SetMinOneHP"){if(auto e=who(0))e->min_one_hp=num(1)!=0;return done;}
    if(n=="GetCurrentHitPoints")return answer(who(0)?who(0)->hp:0);
    if(n=="GetMaxHitPoints")return answer(who(0)?std::max(1,who(0)->max_hp):0);
    if(n=="GetIsDead")return answer(!who(0)||who(0)->dying);
    if(n=="GetIsInCombat")return answer(who(0)&&who(0)->target);
    if(n=="GetIsEnemy"||n=="GetIsFriend"){
        return answer(n=="GetIsEnemy"?enemy(who(0),who(1)):who(0)&&who(1)&&!enemy(who(0),who(1))&&who(0)->faction!=5);
    }
    if(n=="GetObjectSeen"||n=="GetObjectHeard")return answer(who(0)&&who(0)->active&&!who(0)->dying);
    if(n=="GetLastKiller")return V::obj(self->killed_by);
    if(n=="GetAttackTarget"||n=="GetAttemptedAttackTarget")return V::obj(self->target);
    if(n=="GetLastAttacker"||n=="GetLastHostileActor"||n=="GetLastHostileTarget")return V::obj(self->last_enemy);
    if(n=="GetStandardFaction")return answer(who(0)?who(0)->faction:5);
    if(n=="ChangeToStandardFaction"){if(auto e=who(0))e->faction=num(1);return done;}
    if(n=="CancelCombat"){if(auto e=who(0))e->target=0;return done;}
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
        std::vector<std::pair<float,Id>> matches;
        for(auto& [id,e]:entities) {
            if(e.removed||!e.active||e.owner||&e==from||id==module_id||id==area||!(mask&static_cast<int>(e.kind)))continue;
            if(by_tag&&fold(e.tag)!=s0())continue;
            if(creatures) {
                bool matched=true;
                for(auto k:{0,4,6})if(k+1<static_cast<int>(a.size())) {
                    int t=num(k),v=num(k+1);
                    if(t==0 && e.race!=v)matched=false;
                    if(t==1 && ((v!=0)!=(id==player)))matched=false;
                    if(t==2 && std::none_of(e.classes.begin(),e.classes.end(),[&](const auto& cls){return cls.id==v;}))matched=false;
                    if(t==3 && from && (enemy(from,&e)?1:e.faction==5?2:0)!=v)matched=false;
                    if(t==4 && e.dying==(v!=0))matched=false;
                }
                if(!matched)continue;
            }
            matches.emplace_back(gap(origin,e.pose),id);
        }
        std::sort(matches.begin(),matches.end());
        int nth=num(ix+1);
        return V::obj(nth>0&&nth<=static_cast<int>(matches.size())?matches[nth-1].second:0);
    }
    if(n=="CreateObject"){
        auto e=module.spawn(static_cast<ObjectKind>(num(0)),str(1),db.get());
        e.pose=locations[obj(2)];
        auto id=add(std::move(e));auto& created=entities.at(id);
        created.spawned=true;run(created.on_spawn,id);return V::obj(id);
    }
    if(n=="DestroyObject"){
        if(arg(1).f>0)timers.push_back({obj(0),now+arg(1).f,"DestroyObject",{},nullptr,context});
        else remove(obj(0));
        return done;
    }
    if(n=="JumpToObject"){if(auto e=who(0))self->pose=e->pose;return done;}
    if(n=="JumpToLocation"){self->pose=locations[obj(0)];return done;}
    if(n=="PlayAnimation"){self->animation=num(0);self->anim_time=arg(2).f;return done;}
    if(n=="CutsceneAttack"){self->animation=num(1);damage(obj(0),std::max(0,num(3)),self->id);return done;}
    if(n.substr(0,6)=="Action"){schedule(c);return done;}
    if(ncs::utility(c,done,rng,*db,module.minutes_per_hour))return done;
    ++missing[std::string(n)];
    return V::zero(c.result);
}
}
