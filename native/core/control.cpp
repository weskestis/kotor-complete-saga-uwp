// SPDX-License-Identifier: GPL-3.0-or-later
#include "control.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
namespace k1 {
namespace {
float distance(const Pose& a,const Pose& b){return std::hypot(a.x-b.x,a.y-b.y);}
bool hostile(int reputation){return reputation>=0&&reputation<=10;}
constexpr float stick_dead_zone=.02f;
bool visible_content(const Campaign& g,const Entity& owner,Id id){
    const auto* item=g.get(id);
    return item&&item->equipped<0x4000&&(!owner.dying||item->drop||item->item.plot);
}
}
unsigned MenuRepeat::update(unsigned direction,float dt){
    if(!direction || direction!=prior){
        prior=direction;delay=.4f;held=0;
        return 0; // the controller edge already accounts for the first press
    }
    dt=std::clamp(dt,0.f,.1f);
    delay-=dt;held+=dt;
    if(delay>0)return 0;
    delay+=held<1.6f?.115f:.065f;
    return direction;
}
Control::Control(Session& session):s(session){reset_view();}
bool Control::paused() const{return panel!=Panel::Play;}
std::size_t Control::cycle(std::size_t i,std::size_t n,int delta){
    if(!n)return 0;
    if(delta<0)return (i+n-1)%n;
    return (i+(delta>0?1:0))%n;
}
void Control::message(std::string what){toast=std::move(what);timeout=3;}
void Control::open(Panel page) {
    if(panel==Panel::Container && page!=panel)s.game->loot=0;
    panel=page;row=0;depositing=false;sheet={};failed_lock=0;
    s.game->sub_screen=page==Panel::Inventory?2:page==Panel::Party?3:page==Panel::Abilities?4:
                        page==Panel::Map?5:page==Panel::Journal?6:page==Panel::Pause?7:0;
    if(page==Panel::Map)transit.begin(*s.game);
    refresh_list();
    if(panel==Panel::Party)fill_sheet();
}
void Control::refresh_list(){
    auto& g=*s.game;
    list.clear();
    if(panel==Panel::Party){
        for(auto id:g.story.party)if(g.get(id))list.push_back(id);
    }
    if(panel==Panel::Roster){
        // A script may open the roster and then destroy its staged copy of
        // an NPC. Resolve slot numbers again when drawing or accepting it.
        std::vector<Id> selected;
        auto include=[&](Id id){
            if(id!=g.main_pc()&&g.get(id)&&selected.size()<2&&
               std::find(selected.begin(),selected.end(),id)==selected.end())selected.push_back(id);
        };
        for(auto slot:required_slots)
            if(auto it=g.story.available.find(slot);it!=g.story.available.end())include(it->second);
        forced=selected;
        for(auto id:chosen){
            auto prior=last_roster.find(id);
            if(prior==last_roster.end())include(id);
            else if(auto it=g.story.available.find(prior->second);it!=g.story.available.end())include(it->second);
        }
        chosen=std::move(selected);last_roster.clear();
        for(auto [index,id]:g.story.available)if(g.get(id))last_roster[id]=index;
        for(auto [index,id]:g.story.available)if(id!=g.main_pc()&&g.get(id)&&
             (!g.story.selectable.count(index)||g.story.selectable.at(index)||
              std::find(forced.begin(),forced.end(),id)!=forced.end()))list.push_back(id);
    }
    if(panel==Panel::Store){
        if(buying){
            if(auto seller=g.get(shop))for(auto id:seller->inventory)if(quote(id)>=0)list.push_back(id);
        }else for(auto ally:g.story.party)
            if(auto a=g.get(ally))for(auto id:a->inventory)if(quote(id)>=0)list.push_back(id);
    }
    if(panel==Panel::Inventory)for(auto ally:g.story.party)if(ally!=g.leader)
        if(auto member=g.get(ally))for(auto id:member->inventory)if(auto e=g.get(id);e&&!e->equipped)list.push_back(id);
    if(panel==Panel::Container&&depositing){
        for(auto ally:g.story.party)if(auto member=g.get(ally))
            for(auto id:member->inventory)
                if(auto item=g.get(id);item&&!item->equipped&&!item->plot&&!item->item.plot)list.push_back(id);
    }else if(panel==Panel::Inventory||panel==Panel::Container){
        auto owner=g.get(panel==Panel::Inventory?g.leader:g.loot);
        if(owner)for(auto id:owner->inventory){
            if(panel==Panel::Inventory){
                auto item=g.get(id);
                if(item&&item->equipped<0x4000)list.push_back(id);
            }else if(visible_content(g,*owner,id))list.push_back(id);
        }
    }
    if(row>=list.size())row=list.empty()?0:list.size()-1;
}
void Control::items(const Buttons& p){
    auto& g=*s.game;
    if(p.b||p.menu){open(Panel::Play);return;}
    if(panel==Panel::Container&&(p.lb||p.rb)){
        auto container=g.get(g.loot);
        if(!container||container->kind!=ObjectKind::Placeable||!container->has_inventory){
            message("Cannot place items here");return;
        }
        depositing=!depositing;row=0;refresh_list();return;
    }
    if(panel==Panel::Container&&p.y&&!depositing){
        for(auto id:list)g.transfer(id,g.main_pc());
        g.sound_queue.push_back("gui_invadd");open(Panel::Play);return;
    }
    if(list.empty())return;
    row=cycle(row,list.size(),int(p.down)-int(p.up));
    auto id=list.at(row);auto item=g.get(id);
    if(!item)return;
    if(p.x&&panel==Panel::Inventory){
        if(use_item(g,g.leader,id,hostile_item(*item)?target:g.leader)){
            open(Panel::Play);s.refresh();
        }else message(hostile_item(*item)?"Select a target within range":"Cannot use this item");
        return;
    }
    if(p.a||(p.rb&&panel==Panel::Inventory)){
        if(panel==Panel::Container){
            if(depositing){
                if(!g.deposit(id,g.loot)){message("Cannot place this item here");return;}
                if(g.busy()||!g.get(g.loot)){
                    if(panel==Panel::Container)open(Panel::Play);
                    return;
                }
            }else g.transfer(id,g.main_pc());
            g.sound_queue.push_back("gui_invadd");
        }else{
            auto player=g.get(g.leader);
            const auto mask=item->equipped&&!p.rb?0:g.gear.slot(g,*player,*item,p.rb);
            constexpr auto invalid="Cannot equip this item";
            constexpr auto unmet="Equipment requirements not met";
            if(!mask&&!item->equipped){message(invalid);return;}
            g.equip(player->id,id,mask);
            if(item->equipped!=mask){message(unmet);return;}
            if(toast==invalid||toast==unmet){toast.clear();timeout=0;}
            g.sound_queue.push_back("gui_invselect");
        }
        refresh_list();s.refresh();
        if(list.empty()&&panel==Panel::Container&&!depositing){
            auto e=g.get(g.loot);
            if(!e||e->kind!=ObjectKind::Placeable||g.busy())open(Panel::Play);
        }
    }
}
int Control::quote(Id id) const{
    auto& g=*s.game;
    auto a=g.get(shop),b=g.get(id);
    return a&&b?price(*a,*b,buying,buying?markup:markdown):-1;
}
void Control::shop_input(const Buttons& p){
    if(p.b||p.menu){open(Panel::Play);return;}
    if(p.lb||p.rb||p.right||p.left){buying=!buying;row=0;refresh_list();}
    if(list.empty())return;
    row=cycle(row,list.size(),int(p.down)-int(p.up));
    if(p.a){
        if(trade(*s.game,shop,list[row],buying,buying?markup:markdown)){
            message(buying?"Purchased":"Sold");refresh_list();s.refresh();
        }else message(buying?"Not enough credits":"Cannot sell");
    }
}
bool Control::handle(const ncs::Call& c){
    auto& g=*s.game;
    if(c.name=="GetUserActionsPending"){
        auto q=orders.find(c.self);
        auto actor=g.get(c.self);
        return actor&&!actor->dying&&actor->active&&q!=orders.end()&&!q->second.empty();
    }
    if(c.name=="SetLockOrientationInDialog"||c.name=="SetLockHeadFollowInDialog"){
        auto& lock=c.name=="SetLockOrientationInDialog"?orientation_lock:head_lock;
        auto id=c.args.at(0).object;
        if(c.args.at(1).i)lock.insert(id);
        else lock.erase(id);
        return true;
    }
    if(c.name=="HoldWorldFadeInForDialog"){
        hold_fade=true;fade_wait=g.now;
        return true;
    }
    if(c.name=="CancelPostDialogCharacterSwitch"){
        g.restore_leader=0;
        return true;
    }
    if(c.name=="PlayRoomAnimation"){
        const auto& room=c.args.at(0).s;
        auto clip=c.args.at(1).i;
        s.room_clips[room]=clip;
        if(g.module.area==s.layout)play_room(s.geometry,room,clip);
        return true;
    }
    if(c.name=="SetLightsaberPowered"){
        s.combat.lightsaber(c.args.at(0).object,c.args.at(1).i!=0,c.args.at(2).i!=0,c.args.at(3).i!=0);
        return true;
    }
    if(c.name=="DuplicateHeadAppearance"){
        auto source=g.get(c.args.at(1).object);
        auto dest=g.get(c.args.at(0).object);
        if(source&&dest&&s.appearance){
            auto model=s.appearance->model(g,*source);
            if(!model.head.empty()){
                s.head_overrides[dest->id]={model.head,model.face};
                ++g.model_revision;
            }
        }
        return true;
    }
    if(c.name=="ShowTutorialWindow"){
        if(tutorial.begin(g,c))open(Panel::Tutorial);
        return true;
    }
    if(c.name=="RevealMap"){
        auto& v=c.args.at(0).v;
        g.automap.reveal(g,v.x,v.y,c.args.at(1).i);
        return true;
    }
    if(c.name=="PlayPazaak"){
        if(!cards.begin(g,c))return false;
        open(Panel::Cards);return true;
    }
    if(c.name=="ShowUpgradeScreen"){
        if(!workshop.begin(g,c))return false;
        open(Panel::Workshop);return true;
    }
    if(c.name=="ShowGalaxyMap"){
        if(!galaxy.begin(g,c))return false;
        open(Panel::Galaxy);return true;
    }
    if(c.name=="OpenStore"){
        shop=c.args.at(0).object;buying=true;
        markup=c.args.at(2).i;markdown=c.args.at(3).i;
        open(Panel::Store);return true;
    }
    if(c.name=="ShowPartySelectionGUI"){
        editing_party=false;
        required_slots.clear();last_roster.clear();chosen.clear();
        leave_script=c.args.at(0).s;
        for(int i=1;i<=2;++i)if(c.args.at(i).i>=0)required_slots.push_back(c.args.at(i).i);
        for(auto id:g.story.party)if(id!=g.main_pc())chosen.push_back(id);
        open(Panel::Roster);
        return true;
    }
    if(c.name=="ShowLevelUpGUI"){
        if(!levels.begin(g,c))return false;
        open(Panel::Training);return true;
    }
    if(c.name=="PauseGame"){open(c.args.at(0).i?Panel::Pause:Panel::Play);return true;}
    return false;
}
void Control::finish_party(){
    refresh_list();
    auto& g=*s.game;
    for(auto id:g.story.party)if(id!=g.main_pc()&&std::find(chosen.begin(),chosen.end(),id)==chosen.end())
        if(auto e=g.get(id)){stash(g,id);e->active=false;e->target=0;}
    const auto primary=g.main_pc();
    g.story.party.assign(1,primary);
    for(auto id:chosen)if(auto e=g.get(id);e&&id!=g.main_pc()&&g.story.party.size()<3){
        if(!e->active||distance(e->pose,g.entities.at(g.main_pc()).pose)>8)e->pose=g.entities.at(g.main_pc()).pose;
        e->active=true;e->staged_area.clear();e->faction=0;
        for(auto [slot,who]:g.story.available)if(who==id)e->slot=slot;
        g.story.party.push_back(id);
        if(!e->spawned){e->spawned=true;g.run(e->on_spawn,id);}
    }
    if(!g.party_member(g.leader))g.leader=g.main_pc();
    ++g.model_revision;
    open(Panel::Play);
    editing_party=false;
    const auto leave=std::move(leave_script);
    leave_script.clear();
    g.run(leave,g.module_id,{g.leader});
    s.refresh();reset_view();
}
void Control::fill_sheet(){
    auto& g=*s.game;
    const auto* actor=row<list.size()?g.get(list[row]):nullptr;
    sheet.title.clear();sheet.body.clear();
    if(!actor)return;
    using std::to_string;
    const auto& e=*actor;
    static constexpr const char* pages[]={"Attributes","Combat","Skills","Feats","Force powers"};
    sheet.title=pages[sheet.page];
    auto& text=sheet.body;
    auto line=[&](const std::string& label){if(!text.empty())text+="\n";text+=label;};
    auto sign=[](int v){return (v>=0?"+":"")+std::to_string(v);};
    auto stats=g.magic.examine(g,e);
    if(sheet.page==0){
        std::string classes;
        for(auto& cls:e.classes)if(cls.id>=0&&std::size_t(cls.id)<g.rules.classes.size()&&cls.level>0){
            if(!classes.empty())classes+="     /     ";
            classes+=g.rules.classes[cls.id].name+"  "+to_string(cls.level);
        }
        if(!classes.empty())line(classes);
        const int goal=g.growth.next_xp(e);
        line(to_string(e.xp)+" XP      "+(goal<0?"Maximum level":e.xp>=goal?"Ready to level up":
             "Next level at "+to_string(goal)+" XP"));
        line("Alignment     "+to_string(e.alignment)+" / 100");
        for(std::size_t i=0;i<6;++i)line(std::string(ability_names[i])+"     "+to_string(stats.scores[i])+
             "     ("+sign(ability_mod(static_cast<Byte>(stats.scores[i])))+")");
    }else if(sheet.page==1){
        auto& active=stats.active;
        line("Vitality     "+to_string(e.hp+active.temporary_hp)+" / "+to_string(e.max_hp));
        if(e.max_force>0)line("Force     "+to_string(e.force+active.temporary_force)+" / "+to_string(e.max_force));
        line("Defense     "+to_string(stats.defense));
        line("Base attack     "+sign(g.base_attack(e)));
        line("Fortitude     "+sign(stats.saves[0])+"      Reflex     "+sign(stats.saves[1])+
             "      Will     "+sign(stats.saves[2]));
        if(e.dying)line("Incapacitated");
        if(active.poisoned)line("Poisoned");
        if(active.disabled)line("Disabled");
        if(active.rooted)line("Immobilized");
        if(active.invisible)line("Invisible");
        if(active.concealment)line("Concealment     "+to_string(active.concealment)+"%");
        if(active.resistance)line("Force resistance     "+to_string(active.resistance));
    }else if(sheet.page==2){
        for(std::size_t i=0;i<stats.skills.size()&&i<g.rules.skills.size();++i){
            auto& skill=g.rules.skills[i];
            line(skill.name+"     "+(stats.usable[i]?to_string(stats.skills[i]):"Untrained")+
                 "     ("+to_string(e.skills[i])+" ranks, "+ability_keys[skill.ability]+")");
        }
    }else{
        bool feats=sheet.page==3;
        auto tab=g.db->table(feats?"feat":"spells");
        std::set<int> seen;
        auto append=[&](const std::vector<int>& values,bool equipment=false){
            for(int id:values)if(id>=0&&std::size_t(id)<tab.rows()&&seen.insert(id).second){
                int name=tab.integer(id,"name");
                if(name<0)continue;
                auto label=g.db->text(name);
                if(!label.empty())line(label+(equipment?"    (equipment)":""));
            }
        };
        if(feats){append(e.feats);append(g.gear.stats(g,e).feats,true);}
        else{for(auto& cls:e.classes)append(cls.powers);append(e.special_powers);}
        if(text.empty())line(feats?"No feats":"No powers learned");
    }
}
void Control::party(const Buttons& p){
    auto& g=*s.game;
    if(panel==Panel::Roster){
        if(editing_party&&p.b){editing_party=false;open(Panel::Party);return;}
        if(p.b||p.menu){finish_party();return;}
        refresh_list();
        if(list.empty())return;
        row=cycle(row,list.size(),int(p.down)-int(p.up));
        if(p.a){
            auto id=list[row];
            auto it=std::find(chosen.begin(),chosen.end(),id);
            if(std::find(forced.begin(),forced.end(),id)!=forced.end())message("Required companion");
            else if(it!=chosen.end())chosen.erase(it);
            else if(chosen.size()<2)chosen.push_back(id);
            else message("Party is full");
        }
        return;
    }
    if(p.b||p.menu){open(Panel::Play);return;}
    if(list.empty())return;
    auto old_row=row,old_page=sheet.page;
    row=cycle(row,list.size(),int(p.down)-int(p.up));
    sheet.page=cycle(sheet.page,5,int(p.rb)-int(p.lb));
    if(row!=old_row||sheet.page!=old_page)fill_sheet();
    if(p.y){
        // The same area script that opens the map determines whether the
        // party has access to its base. Keep mission-locked crew in place.
        ReturnToBase access;
        if(!g.can_save()||!access.begin(g)||!g.can_save()){
            message("Party changes are unavailable here");return;
        }
        access.cancel(g);
        std::erase_if(required_slots,[&](int index){
            auto it=g.story.available.find(index);
            return it==g.story.available.end()||!g.party_member(it->second);
        });
        bool optional=false;
        for(auto [slot,id]:g.story.available)if(id!=g.main_pc()&&g.get(id)){
            auto permission=g.story.selectable.find(slot);
            if(permission==g.story.selectable.end()||permission->second)optional=true;
            else if(g.party_member(id)&&std::find(required_slots.begin(),required_slots.end(),slot)==required_slots.end())
                required_slots.push_back(slot);
        }
        if(!optional){message("No companions available");return;}
        chosen.clear();last_roster.clear();leave_script.clear();
        for(auto id:g.story.party)if(id!=g.main_pc())chosen.push_back(id);
        editing_party=true;open(Panel::Roster);
        return;
    }
    if(p.x)if(auto e=g.get(list[row])){
        if(levels.begin(g,e->id))open(Panel::Training);
        else message("More experience needed");
        return;
    }
    if(p.a)if(auto e=g.get(list[row]);e&&!e->dying){
        g.leader=e->id;open(Panel::Play);reset_view();
    }
}
void Control::reset_view() {
    auto& g=*s.game;
    target=pinned=0;tracked=g.leader;
    auto& p=g.entities.at(g.leader).pose;
    yaw=std::atan2(p.dir_x,p.dir_y);pitch=s.geometry.environment.pitch;
    Position foot{p.x,p.y,p.z};
    if(s.walk.snap(foot)){
        const auto entry=p;
        p.x=foot.x;p.y=foot.y;p.z=foot.z;
        // Party members share an entry waypoint. Several Manaan exits
        // use a local height while their walkmesh sits 50 m higher.
        // Correct the entire arriving group, including older saves whose
        // leader was already grounded. Respect independent staged positions.
        for(auto id:g.story.party){
            auto member=g.get(id);
            if(!member||!member->active||id==g.leader||distance(member->pose,entry)>.15f)continue;
            auto& at=member->pose;
            if(std::abs(at.z-entry.z)>.1f&&s.walk.surface({at.x,at.y,at.z})>=0)continue;
            at.x=foot.x;at.y=foot.y;at.z=foot.z;
        }
    }
    update_camera();
}
void Control::update_camera(){
    auto& g=*s.game;
    auto& p=g.entities.at(g.leader).pose;
    if(g.talk.cursor.active) {
        if(auto e=g.get(g.talk.speaker)){
            auto& t=e->pose;
            if(e->kind==ObjectKind::Placeable) {
                const auto it=std::find(s.actors.begin(),s.actors.end(),e->id);
                const auto i=std::size_t(it-s.actors.begin());
                if(i<s.specs.size() && s.specs[i].body=="plc_invis") {
                    const auto& tag=g.talk.line().listener;
                    auto listener=tag.empty()?nullptr:g.get(g.dialog_actor(tag));
                    if(listener && listener->active && listener->kind==ObjectKind::Creature) {
                        const auto& b=listener->pose;
                        const auto height=model_height(s.geometry,s.actors,listener->id);
                        const auto view=s.movement.observer({t.x,t.y,t.z},{b.x,b.y,b.z},height,
                                                            std::atan2(b.dir_x,b.dir_y));
                        camera={view.eye,view.yaw,view.pitch};
                        return;
                    }
                }
            }
            float a=std::atan2(t.dir_x,t.dir_y);
            if(!orientation_lock.count(e->id)&&distance(t,p)>.4f)a=std::atan2(p.x-t.x,p.y-t.y);
            const auto h=model_height(s.geometry,s.actors,e->id);
            auto view=s.movement.portrait({t.x,t.y,t.z},h,a);
            camera={view.eye,view.yaw,view.pitch};
            return;
        }
    }
    const auto h=model_height(s.geometry,s.actors,g.leader);
    auto view=s.movement.follow(s.geometry,{p.x,p.y,p.z},h,yaw,pitch);
    camera={view.eye,view.yaw,view.pitch};
}
bool Control::destructible(const Entity& e){
    return e.kind==ObjectKind::Placeable && !e.removed && e.active &&
           !e.plot && !e.dying && e.hp>0 && (!e.on_damaged.empty()||!e.on_death.empty());
}
bool Control::receives_power(const Entity& e){
    // Scripted targets such as the captive pods may be plot-protected.
    // Their spell event decides what happens. This grants no physical attack.
    return e.kind==ObjectKind::Placeable&&!e.on_spell.empty()&&!e.removed&&e.active&&!e.dying;
}
namespace {
bool attackable(const Campaign& game,const Entity& pc,const Entity& e,bool power){
    if(e.dying||!e.active||e.removed)return false;
    if(e.kind==ObjectKind::Creature)return hostile(game.reputation(&pc,&e));
    return power?Control::receives_power(e):Control::destructible(e);
}
std::string cast_error(const Campaign& game,const Entity& pc,const Entity& target,int power){
    auto d=distance(pc.pose,target.pose);
    if((power==49||power==4)&&(d<5.f||d>15.f))
        return "Throw Lightsaber requires a target 5 to 15 m away";
    if(!game.magic.spell_in_range(game,power,pc.pose,target.pose))return "Target out of reach";
    return {};
}
}
void Control::select(int direction) {
    auto& g=*s.game;auto pc=g.get(g.leader);
    if(!pc)return;
    auto& p=pc->pose;
    std::vector<std::pair<float,Id>> possible;
    float closest=1e6f;
    Id score_target=0;
    for(auto& [id,e]:g.entities) {
        if(e.removed||!e.active||e.owner||id==pc->id||std::abs(e.pose.z-p.z)>2.8f)continue;
        bool creature=e.kind==ObjectKind::Creature;
        bool hostile_target=creature&&!e.dying&&hostile(g.reputation(pc,&e));
        bool door=e.kind==ObjectKind::Door;
        if(creature){
            // A defeated actor may retain weapons that cannot be taken. Do
            // not let an empty container win focus over a nearby locker.
            if(e.dying&&(g.party_member(id)||std::none_of(e.inventory.begin(),e.inventory.end(),
                    [&](Id item){return visible_content(g,e,item);})))continue;
            if(!e.dying&&g.party_member(id)&&e.conversation.empty())continue;
        }else if(!door&&e.kind!=ObjectKind::Item&&!(e.kind==ObjectKind::Trigger&&e.trap&&e.trap_known)&&
                 !(e.kind==ObjectKind::Placeable&&(e.usable||e.has_inventory||!e.on_used.empty()||
                                                  destructible(e)||receives_power(e))))continue;
        float d=distance(p,e.pose);
        if(d>((hostile_target||destructible(e)||receives_power(e))?18:7))continue;
        float a=std::atan2(e.pose.x-p.x,e.pose.y-p.y)-yaw;
        a=std::atan2(std::sin(a),std::cos(a));
        if(std::abs(a)>1.64f&&d>1.f)continue;
        if(d>2.4f&&!door&&!s.movement.visible({p.x,p.y,p.z+1.4f},{e.pose.x,e.pose.y,e.pose.z+(receives_power(e)?1.4f:creature?1.25f:.65f)})&&d>4)continue;
        possible.emplace_back(a,id);
        float score=d+2.8f*std::abs(a)+(g.party_member(id)?1.f:0.f)+(door&&e.open?4.f:0.f);
        if(score<closest){score_target=id;closest=score;}
    }
    std::sort(possible.begin(),possible.end());targets.clear();
    for(auto& it:possible)targets.push_back(it.second);
    if(std::find(targets.begin(),targets.end(),pinned)==targets.end())pinned=0;
    target=pinned?pinned:score_target;
    if(direction&&!targets.empty()){
        auto at=std::find(targets.begin(),targets.end(),target)-targets.begin();
        target=pinned=targets[cycle(static_cast<std::size_t>(at),targets.size(),direction)];
    }
    g.focus=target;
}
void Control::move(const Buttons& input,float dt){
    auto& g=*s.game;
    auto& p=g.entities.at(g.leader).pose;
    yaw+=input.yaw*2.75f*dt;
    pitch=std::clamp(pitch+input.pitch*dt*1.45f,-.74f,.38f);
    float f=input.forward,r=input.side;
    const float length=std::hypot(f,r);
    if(wait_for_neutral||length<stick_dead_zone)return;
    auto mod=g.magic.stats(g.leader);
    if(mod.rooted||mod.disabled)return;
    auto& leader=g.entities.at(g.leader);
    leader.target=0;orders.erase(g.leader);
    float v=dt*(leader.stealth?2.25f:4.5f)*mod.speed/std::max(length,1.f);
    float x=(std::sin(yaw)*f+std::cos(yaw)*r)*v;
    float y=(std::cos(yaw)*f-std::sin(yaw)*r)*v;
    Position foot{p.x,p.y,p.z};
    if(s.movement.move(s.walk,foot,x,y)){
        g.move_to(foot.x,foot.y,foot.z,std::atan2(x,y));
    }
}
Id Control::suit_device() const {
    const auto& g=*s.game;
    if(g.code!="manm28ab"&&g.code!="manm28ad")return 0;
    const auto* pc=g.get(g.leader);
    if(!pc||pc->dying)return 0;
    for(auto id:pc->inventory)if(auto item=g.get(id);item&&item_power(*item)==68)return id;
    return 0;
}
void Control::world(const Buttons& p,float dt) {
    auto& g=*s.game;
    if(p.view){hide=!hide;return;}
    if(p.map){open(Panel::Map);return;}
    if(p.powers){show_actions();return;}
    if(p.menu){open(Panel::Pause);return;}
    if(p.y){open(Panel::Inventory);return;}
    if(p.up){open(Panel::Party);return;}
    if(p.down){open(Panel::Journal);return;}
    if(p.right||p.left) {
        auto& ids=g.story.party;
        auto at=std::find(ids.begin(),ids.end(),g.leader)-ids.begin();
        for(std::size_t i=0;i<ids.size();++i) {
            at=static_cast<std::ptrdiff_t>(cycle(static_cast<std::size_t>(at),ids.size(),p.right?1:-1));
            auto e=g.get(ids[at]);if(e&&!e->dying){g.leader=e->id;reset_view();break;}
        }
    }
    if(g.now<g.input_after)return;
    move(p,dt);
    if(g.busy())return;
    const auto shown=target;
    select(int(p.rb)-int(p.lb));
    // Use the prompt the player saw. A newly closer actor must not take
    // the action intended for another target that remains in reach.
    if((p.a||p.x)&&!p.lb&&!p.rb&&!p.left&&!p.right&&shown&&target!=shown&&
       std::find(targets.begin(),targets.end(),shown)!=targets.end()){
        auto prior=g.get(shown);
        if(prior&&distance(g.entities.at(g.leader).pose,prior->pose)<=3.5f)
            target=g.focus=shown;
    }
    if(failed_lock!=target||p.left||p.right||p.b||!timeout)failed_lock=0;
    if(p.b){g.entities.at(g.leader).target=0;orders.erase(g.leader);}
    if(p.x)if(auto id=suit_device()){
        if(use_item(g,g.leader,id,g.leader))message("Sonic emitter activated");
        else message("Sonic emitter unavailable");
        return;
    }
    auto e=g.get(target);
    if(!e||(!p.a&&!p.x))return;
    // Gate scripts may open a door without clearing the lock for future visits.
    // Security must not unlock, damage or enter a passage that is already open.
    if(p.x&&e->kind==ObjectKind::Door&&e->open)return;
    auto& pc=g.entities.at(g.leader);
    if((e->kind==ObjectKind::Creature&&!e->dying&&hostile(g.reputation(&pc,e)))||
       (p.x&&!e->locked&&destructible(*e))){
        orders.erase(g.leader);g.attack(g.leader,e->id);return;
    }
    if(distance(pc.pose,e->pose)>3.5f){message("Move closer");return;}
    if(p.x&&e->locked){
        if(failed_lock==target&&g.bash(target)){
            failed_lock=0;orders.erase(g.leader);message("Bashing lock     B    Stop");return;
        }
        // Some destructible doors first play a scripted lock message.
        // Recheck the lock after that script and require a second press.
        if(!g.unlock(target)&&g.bashable(target)){
            failed_lock=target;
            if(!g.busy()&&g.notification=="Locked")g.notification="Security failed     X    Bash lock";
            else timeout=3;
        }
    }else g.interact(target);
    if(g.loot)open(Panel::Container);
}
void Control::show_actions(){
    auto& game=*s.game;
    auto pc=game.get(game.leader);
    if(!pc)return;
    moves.clear();
    moves.push_back({-1,0,false,true,"Attack","","Use your equipped weapon against the selected enemy."});
    if(pc->stealth||game.gear.stats(game,*pc).can_stealth)
        moves.push_back({-2,0,false,false,pc->stealth?"Leave stealth":"Enter stealth","",
            "Move quietly outside combat. Attacking breaks stealth."});
    auto load=[&](const TwoDA& table,int id,bool power) {
        if(id<0||static_cast<std::size_t>(id)>=table.rows())return;
        if(power&&!table.get(id,"forcepassive").empty())return;
        int name=table.integer(id,"name");
        if(name<0)return;
        bool offensive=!power||table.integer(id,"forcehostile",-1)>=0;
        std::string caption=game.db->text(name);
        if(caption.empty())return;
        auto icon=table.get(id,power?"iconresref":"icon");
        auto text=game.db->text(table.integer(id,power?"spelldesc":"description"));
        moves.push_back({id,power?game.magic.cost(game,*pc,id):0,
                           power,offensive,std::move(caption),std::move(icon),std::move(text)});
    };
    auto feats=pc->feats;
    auto equipment=game.gear.stats(game,*pc);
    feats.insert(feats.end(),equipment.feats.begin(),equipment.feats.end());
    auto table=game.db->table("feat");
    for(auto id:feats){
        if(id<0||static_cast<std::size_t>(id)>=table.rows())continue;
        auto name=table.get(id,"label");
        auto contains=[&](const char* token){return name.find(token)!=std::string::npos;};
        auto melee=contains("POWER_ATTACK")||contains("FLURRY")||contains("CRITICAL_STRIKE")||contains("WHIRLWIND_ATTACK");
        auto ranged=contains("POWER_BLAST")||contains("RAPID_SHOT")||contains("SNIPER_SHOT")||contains("MULTI_SHOT");
        if(equipment.main.ranged?ranged:melee)load(table,id,false);
    }
    auto spells=game.db->table("spells");
    std::set<int> powers(pc->special_powers.begin(),pc->special_powers.end());
    for(auto& cl:pc->classes)powers.insert(cl.powers.begin(),cl.powers.end());
    for(auto spell:powers)
        if(spell>=0&&static_cast<std::size_t>(spell)<spells.rows()&&spells.integer(spell,"usertype")==1)
            load(spells,spell,true);
    open(Panel::Abilities);
}
const std::deque<Control::Plan>& Control::plan() const{
    static const std::deque<Plan> empty;
    auto found=orders.find(s.game->leader);
    return found==orders.end()?empty:found->second;
}
void Control::actions(const Buttons& p){
    if(p.b||p.menu||p.powers){open(Panel::Play);return;}
    auto& game=*s.game;
    auto pc=game.get(game.leader);if(!pc)return;
    if(p.y){game.solo=!game.solo;return;}
    if(p.left||p.right){
        game.party_ai=int(cycle(std::size_t(std::clamp(game.party_ai,0,2)),3,p.right?1:-1));
        if(game.party_ai==2)for(auto id:game.story.party){
            if(id==game.leader)continue;
            if(auto it=orders.find(id);it!=orders.end()&&!it->second.empty())continue;
            if(auto member=game.get(id))member->target=0;
        }
    }
    if(p.lb||p.rb)select(p.rb?1:-1);
    auto& queue=orders[pc->id];
    if(p.view){if(!queue.empty())queue.pop_back();return;}
    if(moves.empty())return;
    row=cycle(row,moves.size(),int(p.down)-int(p.up));
    if(!p.a&&!p.x)return;
    const auto& move=moves.at(row);
    if(move.id==-2){
        if(!pc->stealth){
            for(auto& [id,e]:game.entities){
                if(e.removed||!e.active||e.dying)continue;
                if(pc->target||e.target==pc->id){message("Leave combat first");return;}
            }
            if(!game.gear.stats(game,*pc).can_stealth){message("Stealth unavailable");return;}
        }
        pc->stealth=!pc->stealth;message(pc->stealth?"Stealth on":"Stealth off");
        open(Panel::Play);return;
    }
    auto e=game.get(target);
    if(move.offensive&&(!e||!attackable(game,*pc,*e,move.power))){
        message("Select a valid target with LB or RB first");return;
    }
    auto dest=move.offensive?e:pc;
    if(move.offensive&&move.power){
        auto error=cast_error(game,*pc,*dest,move.id);
        if(!error.empty()){message(std::move(error));return;}
    }
    if(queue.size()>=4){message("Queue full. View removes the last action.");return;}
    queue.push_back({move,dest->id});
    if(p.a)open(Panel::Play);
}
void Control::process_orders(float dt){
    auto& game=*s.game;
    if(game.busy()||game.restricted||s.mini.active()||game.now<game.input_after)return;
    for(auto& [id,queue]:orders){
        if(queue.empty())continue;
        auto pc=game.get(id);
        if(!pc||pc->dying||!pc->active||!game.party_member(id)){queue.clear();continue;}
        if(pc->cooldown>dt||!pc->commandable||game.magic.stats(id).disabled)continue;
        auto& action=queue.front();
        auto& move=action.action;
        auto dest=game.get(action.target);
        if(!dest||dest->dying||!dest->active||(move.offensive&&!attackable(game,*pc,*dest,move.power))){
            queue.pop_front();continue;
        }
        if(move.power){
            auto error=move.offensive?cast_error(game,*pc,*dest,move.id):std::string{};
            if(!error.empty())message(std::move(error));
            else if(game.magic.cast(game,id,dest->id,move.id))pc->cooldown=3;
            else if(!game.magic.equipment_allows(game,*pc,move.id))
                message("Check your armor or weapon for this power");
            else if(pc->force+game.magic.stats(id).temporary_force<game.magic.cost(game,*pc,move.id))
                message("Not enough Force points");
            else message("Power unavailable");
        }else{
            // Approach first so a three-second feat cannot expire in transit.
            game.attack(id,dest->id);
            auto range=game.gear.stats(game,*pc).main.range;
            if(distance(pc->pose,dest->pose)>std::max(1.8f,range)||
                (distance(pc->pose,dest->pose)>1.8f&&game.line_of_sight&&!game.line_of_sight(pc->pose,dest->pose)))continue;
            if(move.id>=0){
                Task feat;
                feat.owner=id;feat.type="ActionUseFeat";
                feat.args={ncs::Value::integer(move.id),ncs::Value::obj(dest->id)};
                if(!game.magic.task(game,feat))message("Unable to use feat");
            }
        }
        queue.pop_front();
        if(game.busy()||paused())return;
    }
}
void Control::step(const Buttons& p,float dt) {
    auto& g=*s.game;
    const bool walking=std::hypot(p.forward,p.side)>=stick_dead_zone;
    if(!walking)wait_for_neutral=false;
    if(timeout>0&&!(failed_lock&&g.talk.cursor.active))timeout=std::max(0.f,timeout-dt);
    if(panel==Panel::Inventory||panel==Panel::Container){items(p);return;}
    if(panel==Panel::Map){
        if(p.b||p.map||p.menu){transit.cancel(g);open(Panel::Play);}
        else if(p.x&&transit.active())open(Panel::Transit);
        return;
    }
    if(panel==Panel::Tutorial){
        if(p.b||p.menu)tutorial.cancel(g);
        else if(p.a)tutorial.choose(g,0);
        if(!tutorial.active())open(Panel::Play);
        return;
    }
    if(panel==Panel::Transit){
        row=cycle(row,transit.options.size(),int(p.down)-int(p.up));
        if(p.b||p.menu){transit.cancel(g);open(Panel::Play);}
        else if(p.a&&row<transit.options.size()){
            auto selected=row;
            open(Panel::Play);transit.choose(g,selected);
        }
        return;
    }
    if(panel==Panel::Abilities){actions(p);return;}
    if(panel==Panel::Training){
        row=cycle(row,levels.options.size(),int(p.down)-int(p.up));
        if(p.b||p.menu){levels.cancel(g);row=0;}
        else if(p.a&&row<levels.options.size()){levels.choose(g,row);row=0;}
        if(!levels.active()&&panel==Panel::Training){
            if(levels.committed){s.refresh();message("Level up");}
            open(Panel::Play);
        }
        return;
    }
    if(panel==Panel::Galaxy){
        row=cycle(row,galaxy.options.size(),int(p.down)-int(p.up));
        if(p.b){galaxy.cancel(g);row=0;}
        else if(p.a&&row<galaxy.options.size()){galaxy.choose(g,row);row=0;}
        if(!galaxy.active()&&panel==Panel::Galaxy)open(Panel::Play);
        return;
    }
    if(panel==Panel::Cards||panel==Panel::Workshop){
        auto menu=panel;
        bool playing=panel==Panel::Cards;
        const auto n=playing?cards.options.size():workshop.options.size();
        row=cycle(row,n,int(p.down)-int(p.up));
        if(playing&&(p.left||p.right))cards.adjust(p.right?1:-1);
        if(p.b){
            if(playing)cards.cancel(g);
            else workshop.cancel(g);
            row=0;
        }else if(p.a&&row<n){
            if(playing)cards.choose(g,row);else workshop.choose(g,row);
            row=0;
        }
        if(menu==panel&&!(playing?cards.active():workshop.active())){open(Panel::Play);s.refresh();}
        return;
    }
    if(panel==Panel::Store){shop_input(p);return;}
    if(panel==Panel::Party||panel==Panel::Roster){party(p);return;}
    if(paused())return;
    if(g.movies.empty()&&!g.transition.module.empty()){
        if(g.transition.movies.empty()){
            orders.clear();orientation_lock.clear();head_lock.clear();hold_fade=false;
        }
        auto revision=s.revision;
        s.travel();
        // A film may be queued either before or after a module load.
        if(s.revision!=revision){
            reset_view();
            // The new camera may face a different direction. On the Hawk
            // the return trigger is less than a metre behind the arrival
            // point. Keep camera and UI input live while the stick recentres.
            wait_for_neutral=walking;
        }
        if(!g.movies.empty())return;
    }
    if(!g.movies.empty())return;
    if(g.talk.cursor.active) {
        auto& t=g.talk;
        if(!t.paused){
            t.selected=cycle(t.selected,t.responses.size(),int(p.down)-int(p.up));
            if(p.a||p.x)g.reply(t.selected);
        }
    }else if(s.mini.active()){
        if(p.menu)open(Panel::Pause);
        else s.mini.tick(dt,std::clamp(p.side+p.yaw,-1.f,1.f),std::clamp(p.forward+p.pitch,-1.f,1.f),p.held||p.a);
    }else world(p,dt);
    if(paused())return;
    process_orders(dt);
    if(paused())return;
    g.tick(dt);
    if(!s.mini.active())g.automap.explore(g);
    if(tracked!=g.leader)reset_view();
    if(!g.notification.empty()){message(g.notification);g.notification.clear();}
    if(line!=g.talk.revision){line=g.talk.revision;elapsed=0;}
    else elapsed+=dt;
    while(g.fades.size()>1&&g.fades[1].at<=g.now)g.fades.pop_front();
    if(!g.fades.empty()&&g.fades.front().at<=g.now){
        auto& f=g.fades.front();
        auto a=f.seconds>0?std::min(1.f,float(g.now-f.at)/f.seconds):1.f;
        fade=f.fade_out?a:1.f-a;
        color={f.r,f.g,f.b};
    }else fade=0;
    if(hold_fade){
        if(g.talk.cursor.active||g.now-fade_wait>12)hold_fade=false;
        else {color={};fade=1;}
    }
    auto pc=g.get(g.leader);
    if(pc&&pc->dying&&!g.busy())open(Panel::Dead);
    s.refresh();s.pose(dt);update_camera();
}
}
