// SPDX-License-Identifier: GPL-3.0-or-later
#include "session.hpp"
#include "animation.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace k1 {
namespace {
Instance transform(const Entity& e) {
    Instance inst;
    inst.origin={e.pose.x,e.pose.y,e.pose.z};
    inst.yaw=std::atan2(e.pose.dir_x,e.pose.dir_y);inst.visible=e.active&&!e.removed;
    if(e.kind==ObjectKind::Door||e.kind==ObjectKind::Placeable) {
        inst.yaw=-e.bearing;
        inst.clip=e.kind==ObjectKind::Door?(e.open?"opened1":"closed"):placeable_clip(e.animation_state,e.open);
        inst.loop=false;
    }
    return inst;
}
bool same(const ModelSpec& a,const ModelSpec& b) {
    return a.body==b.body&&a.skin==b.skin&&a.head==b.head&&a.face==b.face&&a.rightHand==b.rightHand&&a.leftHand==b.leftHand&&a.mask==b.mask;
}
}
void Session::choose(std::size_t slot) {
    const auto id=rules.choices.at(slot).profession;
    hero=new_character(rules,id,rules.classes.at(id).recommended);
    choice=slot;selected=0;
}
void Session::reset_skills(){choose(choice);}
Session load_session(const std::filesystem::path& root) {
    Session s;
    s.database=std::make_shared<Resources>(root);
    const auto& db=*s.database;
    s.keys=db.count();
    s.rules=load_rules(db);
    s.area=load_module(root,"end_m01aa",&db);
    s.layout="m01aa";
    s.geometry=load_geometry(db,s.layout);
    s.walk=load_walk(db,s.layout);
    if(s.geometry.indices.empty() || s.geometry.rooms!=s.area.rooms.size())
        throw std::runtime_error("Endar Spire layout does not match area");
    if(db.has("nwscript",2009)&&db.has("appearance",2017)) {
        s.appearance=std::make_unique<Appearance>(db);
        s.media=std::make_unique<MediaIndex>(db);
    }
    s.choose(2);
    return s;
}
void Session::start(std::string name,int visual,const std::function<void(Entity&)>& setup) {
    if(!full())throw std::runtime_error("Install the full PC data for campaign play");
    game=std::make_unique<Campaign>(database,area,hero,rules.choices.at(choice),std::move(name),visual);
    if(setup)setup(*game->get(Campaign::player));
    combat={};room_clips.clear();head_overrides.clear();
    game->begin();
    refresh(true);
}
void Session::resume(const std::filesystem::path& file){
    auto restored=Campaign::restore(database,file);
    // Area construction can still fail after a slot decodes. Temporarily
    // retain the paused world without copying its textures. Bind the new
    // callbacks to this Session so navigation and animation stay valid.
    Session previous;
    auto exchange_world=[&]{
        using std::swap;
        swap(game,previous.game);swap(geometry,previous.geometry);
        swap(walk,previous.walk);swap(movement,previous.movement);
        swap(navigator,previous.navigator);swap(mini,previous.mini);
        swap(combat,previous.combat);swap(actors,previous.actors);
        swap(specs,previous.specs);swap(layout,previous.layout);
        swap(location,previous.location);swap(room_clips,previous.room_clips);
        swap(head_overrides,previous.head_overrides);swap(drawn,previous.drawn);
    };
    previous.revision=revision;
    exchange_world();
    game=std::move(restored);
    try{refresh(true);}
    catch(...){exchange_world();revision=previous.revision;throw;}
}
void Session::travel(){
    if(!game||game->transition.module.empty()||!game->movies.empty())return;
    auto transfer=game->transition;
    if(!transfer.movies.empty()){
        for(auto& m:transfer.movies)game->movies.push_back(m);
        game->transition.movies.clear();return;
    }
    auto next=load_module(database->root(),transfer.module,database.get());
    auto previous=std::move(game->transition);
    room_clips.clear();head_overrides.clear();
    game->enter_module(std::move(next),previous.module,previous.waypoint);
    refresh(true);
}
void Session::refresh(bool change_area) {
    if(!game||(!change_area&&drawn==game->model_revision))return;
    const auto& current=game->module;
    if(change_area)mini.open(*game);
    std::vector<Id> ids;
    std::vector<std::pair<ModelSpec,Instance>> models;
    if(!mini.active())for(auto& [id,e]:game->entities) {
        if(e.removed||e.owner||!e.active||id==Campaign::area||id==Campaign::module_id)continue;
        auto model=appearance->model(*game,e);
        if(model.body.empty())continue;
        if(auto face=head_overrides.find(id);face!=head_overrides.end()){
            model.head=face->second.first;
            model.face=face->second.second;
        }
        ids.push_back(id);models.emplace_back(std::move(model),transform(e));
    }
    if(!change_area && ids==actors && models.size()==specs.size()) {
        bool match=true;
        for(std::size_t i=0;i<models.size();++i)if(!same(specs[i],models[i].first)){match=false;break;}
        if(match){drawn=game->model_revision;return;}
    }
    if(change_area){
        auto updated=load_geometry(*database,current.area);
        apply_environment(updated,*database,current);
        for(const auto& [name,clip]:room_clips)play_room(updated,name,clip);
        if(mini.active())mini.append(updated);
        else append_models(updated,*database,models);
        auto floors=load_walk(*database,current.area);
        walk=std::move(floors);layout=current.area;
        location=database->text(current.name_ref);
        geometry=std::move(updated);
    }else if(!mini.active())replace_models(geometry,*database,models);
    movement.rebuild(geometry,database.get());
    if(!mini.active())navigator.attach(*game,walk,movement);
    game->line_of_sight=[this](const Pose& a,const Pose& b) {return movement.visible({a.x,a.y,a.z+1.4f},{b.x,b.y,b.z+1.4f});};
    actors=std::move(ids);
    specs.clear();for(auto& m:models)specs.push_back(std::move(m.first));
    if(!mini.active()){
        combat.prepare(*database,geometry,specs,actors);
        game->animation_duration=[this](Id id,int animation,float rate,float requested){
            const Motion* motion=nullptr;
            auto it=std::find(actors.begin(),actors.end(),id);
            if(it!=actors.end()&&layout==game->module.area)
                motion=geometry.rigs.at(static_cast<std::size_t>(it-actors.begin())).motion.get();
            return script_duration(motion,animation,rate,requested);
        };
        game->magic.visual=[this](Id id,int effect,float duration,Id source){
            if(duration==0)combat.visual(id,effect,duration,game->now,source);
        };
        game->magic.visual_at=[this](const Pose& p,int effect,float duration){combat.visual_at({p.x,p.y,p.z},effect,duration,game->now);};
        game->magic.casting=[this](Id actor,Id target,int spell,const Pose& at){
            combat.cast(actor,target,spell,{at.x,at.y,at.z},game->now);
        };
        game->attack_event=[this](Id a,Id b,int result,bool ranged,bool offhand){
            combat.strike(a,b,result,ranged,offhand,game->now);
        };
        if(change_area)game->automap.explore(*game);
    }
    drawn=game->model_revision;++revision;
    pose(0);
}
void Session::pose(float dt) {
    if(!game)return;
    movement.blockers.clear();
    if(mini.active()){mini.pose(geometry);return;}
    for(std::size_t j=0;j<actors.size();++j) {
        auto& instance=geometry.instances[j];
        auto e=game->get(actors[j]);
        if(!e||!e->active){instance.visible=false;continue;}
        auto next=transform(*e);
        bool creature=e->kind==ObjectKind::Creature;
        bool door=e->kind==ObjectKind::Door;
        bool prop=e->kind==ObjectKind::Placeable;
        if(creature) {
            float speed=dt>0?std::hypot(next.origin.x-instance.origin.x,next.origin.y-instance.origin.y)/dt:0;
            if(e->dying){next.clip="die";next.loop=false;}
            else if(e->anim_time>0&&e->animation==-3){
                auto& w=specs[j].rightHand;
                next.clip=w.empty()?"g1a1":w.find("pstl")!=std::string::npos?"b5a1":w.find("rfl")!=std::string::npos?"b6a1":"c2a1";
                next.loop=false;
            }
            else if(speed>.12f)next.clip=speed>2.9f?"run":"walk";
            else if(game->talk.cursor.active&&game->talk.speaker==e->id)next.clip="tlknorm";
            else next.clip="pause1";
        } else if(door||prop) {
            const std::string opening=door?"opening1":"close2open",closing=door?"closing1":"open2close";
            auto changing=e->open?opening:closing;
            auto rig=geometry.rigs.at(j).motion;
            float duration=rig?rig->duration(changing):0;
            if(duration<=0)duration=1;
            const bool resting=door||instance.clip=="open"||instance.clip=="close";
            const bool shutOrOpen=door||next.clip=="open"||next.clip=="close";
            if(shutOrOpen&&((resting&&instance.clip!=next.clip&&instance.clip!=changing)||
               (instance.clip==changing&&instance.clipTime<duration)))
                next.clip=changing;
        }
        next.clipTime=instance.clip==next.clip?std::max(0.f,instance.clipTime)+dt:0;
        // Tool use is interruptible by movement, combat or dialogue. A
        // scripted PlayAnimation still owns the entire pose as requested.
        const bool tool=interaction_motion::tool(e->animation);
        if(tool&&(next.clip!="pause1"||e->target||game->busy()||game->restricted))
            e->anim_time=0; // Do not resume a mine gesture after walking away.
        if(e->kind==ObjectKind::Trigger){
            next.clip=trap_motion::clip(e->anim_time>0?e->animation:-1);
            next.loop=next.clip=="default";
            next.clipTime=static_cast<float>(std::max(0.,game->now-e->animation_start));
            if(auto rig=geometry.rigs.at(j).motion;rig&&!next.loop){
                auto length=rig->duration(next.clip);
                if(length>0)e->anim_time=std::min(e->anim_time,std::max(.001f,length-next.clipTime));
            }
        }else if(!e->dying&&(e->animation>=0||tool)&&(e->animation_loop||e->anim_time>0))
            script_animation(geometry.rigs.at(j).motion.get(),e->animation,e->animation_rate,
                             static_cast<float>(game->now-e->animation_start),next);
        instance=std::move(next);
        if((door&&!e->open)||(prop&&(e->usable||e->has_inventory))||
            (creature&&!e->dying&&!game->party_member(e->id))) {
            auto block=movement.obstacle(geometry,j,creature);
            block.owner=e->id;
            if(block.valid())movement.blockers.push_back(block);
        }
    }
    combat.pose(*game,geometry,actors,specs,&walk);
}
}
