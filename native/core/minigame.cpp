// SPDX-License-Identifier: GPL-3.0-or-later
// Odyssey track followers use ARE parameters, LYT placement, MDL animation
// hooks, collision meshes and the same NCS action host as the campaign.
#include "minigame.hpp"
#include "animation.hpp"
#include "archive.hpp"
#include "campaign.hpp"
#include <algorithm>
#include <cmath>
#include <locale>
#include <sstream>
#include <stdexcept>

namespace k1 {
namespace {
using P=Position;
using V=ncs::Value;
using archive::Gff;
using archive::U32;
using archive::ensure;
using archive::absent;
using archive::lower;
constexpr float rad=.01745329251994f;
constexpr std::size_t no_instance=std::size_t(-1);
P operator+(P a,P b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
P operator-(P a,P b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
P operator*(P a,float s){return {a.x*s,a.y*s,a.z*s};}
float dot(P a,P b){return a.x*b.x+a.y*b.y+a.z*b.z;}
float length(P a){return std::sqrt(dot(a,a));}
P unit(P a){auto d=length(a);return d>.00001f?a*(1.f/d):P{0,1,0};}
P axis(const Bone& t,int i){return {t.m[0][i],t.m[1][i],t.m[2][i]};}
P rotate(P p,float yaw,float pitch){
    const float dy=std::cos(pitch)*p.y-std::sin(pitch)*p.z;
    return {p.x*std::cos(yaw)+dy*std::sin(yaw),dy*std::cos(yaw)-p.x*std::sin(yaw),
            p.y*std::sin(pitch)+p.z*std::cos(pitch)};
}
P position(ncs::Vector v){return {v.x,v.y,v.z};}
V vector_value(P v){return V::vector(v.x,v.y,v.z);}
float approach(float old,float target,float delta){
    return old+std::clamp(target-old,-delta,delta);
}
float segment_distance2(P a,P b){
    P d=b-a;
    float t=std::clamp(-dot(a,d)/std::max(.000001f,dot(d,d)),0.f,1.f);
    P closest=a+d*t;
    return dot(closest,closest);
}
bool triangle_contact(P p,P a,P b,P c,float radius){
    // The race uses the XY bump plane. Ignore the height of the authored
    // collision hull, including the low slabs used by desert tracks.
    a.z=b.z=c.z=p.z=0;
    a=a-p;b=b-p;c=c-p;
    auto cross=[](P v,P w){return v.x*w.y-v.y*w.x;};
    float ab=cross(a,b),bc=cross(b,c),ca=cross(c,a);
    if(std::abs(ab+bc+ca)>.00001f&&((ab>=0&&bc>=0&&ca>=0)||(ab<=0&&bc<=0&&ca<=0)))return true;
    return std::min({segment_distance2(a,b),segment_distance2(b,c),segment_distance2(c,a)})<=radius*radius;
}
std::map<std::string,P> placements(const Resources& db,const std::string& layout) {
    auto data=db.read(layout,3000);
    ensure(data.size()<=1024*1024,"Oversized minigame layout");
    std::istringstream in(std::string(data.begin(),data.end()));
    in.imbue(std::locale::classic());
    std::map<std::string,P> result;
    std::string token;
    while(in>>token)if(token=="trackcount"||token=="obstaclecount"){
        unsigned count=0;
        ensure((in>>count)&&count<=512,"Invalid track count");
        for(unsigned i=0;i<count;++i) {
            P p;
            ensure((in>>token>>p.x>>p.y>>p.z)&&length(p)<1000000,"Invalid track placement");
            result[lower(token)]=p;
        }
    }
    return result;
}
struct Gun {
    std::string gun,model,fire,hit;
    int damage=0,target=0;
    float speed=0,life=0,delay=0,cooldown=0,radius=0,horizontal=0,vertical=0,inaccuracy=0;
    P muzzle{};
};
struct Clip {
    std::string name;
    float start=0;
    bool loop=false;
};
struct Mesh {
    std::string ref;
    bool rotating=true;
    std::size_t instance=no_instance;
    P mount{};
};
struct Follower {
    Id id=0;
    bool obstacle=false,trigger=false,contact=false;
    int hp=1,max_hp=1,loops=-1;
    float yaw=0,pitch=0,radius=0,invincibility=0,immune=0,track_time=0,duration=0;
    P origin{},pos{},last{},front{0,1,0};
    std::string track,death,engine;
    motion::Stunt path;
    std::map<std::string,std::string> scripts;
    std::vector<Mesh> meshes;
    std::vector<P> collision;
    std::vector<Gun> guns;
    std::deque<Clip> clips;
    template<class Duration>
    void layers(float clock,Duration length,std::vector<Instance::Layer>& out) const {
        out.clear();
        for(const auto& track:clips) {
            const auto elapsed=clock-track.start;
            const auto seconds=length(track.name);
            // Zero-length keys select a dial or digit and stay latched.
            if(seconds<0 || elapsed<0 || (!track.loop && seconds>0 && elapsed>seconds)) continue;
            out.push_back({track.name,elapsed,track.loop});
        }
    }
    void sample(float elapsed,P offset={}) {
        last=pos;
        Bone frame;
        track_time+=elapsed;
        if(duration>0&&track_time>=duration){
            if(loops>0)--loops;
            if(loops!=0)track_time=std::fmod(track_time,duration);
            else track_time=duration;
        }
        motion::sample_hook(path,duration>0?"track":"",track_time,false,frame);
        pos=origin+frame.point(offset);
        front=unit(axis(frame,1));
        yaw=std::atan2(front.x,front.y);
        pitch=std::asin(std::clamp(front.z,-1.f,1.f));
    }
    bool touches(P p,float r)const {
        p=p-origin;
        for(std::size_t i=2;i<collision.size();i+=3)
            if(triangle_contact(p,collision[i-2],collision[i-1],collision[i],r))return true;
        return false;
    }
};
struct Bolt {
    P pos{},velocity{};
    float remaining=0;
    Id shooter=0;
    int damage=0,target=0;
    std::size_t instance=no_instance;
    std::string model,sound;
};
U32 child(const Gff& g,U32 row,const char* key) {
    return g.field(row,key,14,absent);
}
}

struct Minigame::State {
    Campaign& game;
    MiniView hud;
    std::vector<Follower> actors;
    std::vector<Bolt> bolts;
    std::map<Id,std::size_t> indices;
    std::size_t enemies=0;
    float speed=0,minimum=0,maximum=0,acceleration=0,sideways=0,travel=0,lateral=0,clock=0;
    float next_heartbeat=0,start=-1,feedback_until=0,flash=0,blur_ratio=0;
    bool pressed=false,finished=false,blur=false;
    P offset{},positive{},negative{},infinite{},target_offset{};
    Bone camera;
    motion::Stunt cameraModel;
    std::vector<Instance::Layer> cameraLayers;
    Id last_follower=0,last_obstacle=0,last_shooter=0;
    int last_damage=0,last_hp_change=0,last_target=0;
    std::string feedback;

    explicit State(Campaign& g):game(g){}
    Follower& player(){return actors.front();}
    Follower* find(Id id) {
        auto it=indices.find(id);
        return it==indices.end()?nullptr:&actors[it->second];
    }
    void event(Follower& f,const char* script,Id other=0){
        auto s=f.scripts.find(script);
        if(s!=f.scripts.end())game.run(s->second,f.id,{other});
    }
    void sound(const std::string& ref){
        if(!ref.empty()&&game.sound_queue.size()<64)game.sound_queue.push_back(ref);
    }
    void notice(std::string text){
        feedback_until=clock+.55f;feedback=std::move(text);
    }
    void load(const Gff& data,U32 root);
    void hit(Follower& f,int amount);
    void shoot(Follower& f,Gun& gun,P direction);
    void fly(float dt);
    void race(float dt,float control,bool fire);
    void turret(float dt,float x,float y,bool fire);
    void update_view();
    V command(const ncs::Call& c);
};

void Minigame::State::load(const Gff& g,U32 root){
    auto& db=*game.db;
    auto layout=placements(db,game.module.area);
    auto player_row=child(g,root,"Player");
    ensure(player_row!=absent,"Missing minigame player");
    auto type=g.integer(root,"Type");
    ensure(type==1||type==2,"Unsupported minigame type");
    hud.race=type==1;
    hud.music=g.ref(root,"Music",false);
    if(hud.music==" ")hud.music.clear();
    hud.fov=g.number(root,"CameraViewAngle",65);
    hud.near_clip=g.number(root,"Near_Clip",.1f);
    hud.far_clip=g.number(root,"Far_Clip",2000);
    travel=g.number(root,"MovementPerSec",100);
    lateral=g.number(root,"LateralAccel",300);
    minimum=g.number(player_row,"Minimum_Speed");
    maximum=g.number(player_row,"Maximum_Speed");
    auto number=[&](const char* key){return g.number(player_row,key);};
    positive={number("TunnelXPos"),number("TunnelYPos"),number("TunnelZPos")};
    negative={number("TunnelXNeg"),number("TunnelYNeg"),number("TunnelZNeg")};
    offset={number("Start_Offset_X"),number("Start_Offset_Y"),number("Start_Offset_Z")};
    target_offset={number("Target_Offset_X"),number("Target_Offset_Y"),number("Target_Offset_Z")};
    if(g.field(player_row,"TunnelInfinite",17,absent)!=absent) {
        auto values=g.vector(player_row,"TunnelInfinite",false);
        infinite={values[0],values[1],values[2]};
    }
    std::size_t budget=128u*1024*1024;
    auto enemy_rows=g.list("Enemies",false,root);
    auto obstacles=g.list("Obstacles",false,root);
    ensure(enemy_rows.size()<=128&&obstacles.size()<=256,"Too many minigame objects");
    enemies=enemy_rows.size();
    actors.reserve(1+enemies+obstacles.size());
    auto add=[&](U32 row,bool obstacle){
        Follower f;
        f.obstacle=obstacle;f.track=g.ref(row,obstacle?"Name":"Track");
        auto placement=layout.find(f.track);
        ensure(placement!=layout.end(),"Track missing in layout");
        f.origin=placement->second;
        if(!obstacle){
            f.path=motion::load_hook(db,f.track,"modelhook",budget);
            ensure(bool(f.path),"Missing track model hook");
            f.duration=motion::duration(f.path,"track");
            f.loops=g.integer(row,"Num_Loops",-1);
            f.radius=g.number(row,"Sphere_Radius");
            f.invincibility=g.number(row,"Invince_Period");
            f.trigger=g.integer(row,"Trigger")!=0;
            f.hp=g.integer(row,"Hit_Points",1);
            f.max_hp=g.integer(row,"Max_HPs",f.hp);
            auto sounds=child(g,row,"Sounds");
            if(sounds!=absent){
                f.death=g.ref(sounds,"Death",false);
                f.engine=g.ref(sounds,"Engine",false);
            }
            for(auto model:g.list("Models",false,row)){
                auto ref=g.ref(model,"Model");
                ensure(f.meshes.size()<16,"Too many follower meshes");
                f.meshes.push_back({ref,g.integer(model,"RotatingModel")!=0});
            }
            for(auto bank:g.list("Gun_Banks",false,row)){
                ensure(f.guns.size()<8,"Too many gun banks");
                auto bullet=child(g,bank,"Bullet");
                ensure(bullet!=absent,"Missing bullet parameters");
                Gun weapon;
                weapon.gun=g.ref(bank,"Gun_Model",false);
                weapon.model=g.ref(bullet,"Bullet_Model",false);
                weapon.damage=g.integer(bullet,"Damage");
                weapon.target=g.integer(bullet,"Target_Type");
                weapon.fire=g.ref(bank,"Fire_Sound",false);
                weapon.hit=g.ref(bullet,"Collision_Sound",false);
                weapon.speed=g.number(bullet,"Speed");
                weapon.life=g.number(bullet,"Lifespan");
                weapon.delay=g.number(bullet,"Rate_Of_Fire");
                weapon.radius=g.number(bank,"Sensing_Radius");
                weapon.horizontal=g.number(bank,"Horiz_Spread");
                weapon.vertical=g.number(bank,"Vert_Spread");
                weapon.inaccuracy=g.number(bank,"Inaccuracy");
                if(!f.meshes.empty()){
                    auto hook="gunbank"+std::to_string(g.integer(bank,"BankID"));
                    Bone mount,muzzle;
                    auto node=motion::load_hook(db,f.meshes.front().ref,hook,budget);
                    motion::sample_hook(node,"",0,false,mount);
                    if(!weapon.gun.empty()&&weapon.gun!="mgg_null"){
                        f.meshes.push_back({weapon.gun,true,no_instance,mount.point({})});
                        node=motion::load_hook(db,weapon.gun,"bullethook0",budget);
                        motion::sample_hook(node,"",0,false,muzzle);
                    }
                    weapon.muzzle=mount.point(muzzle.point({}));
                }
                f.guns.push_back(std::move(weapon));
            }
        } else {
            f.meshes.push_back({f.track});
            f.collision=collision_mesh(db,f.track);
        }
        auto scripts=child(g,row,"Scripts");
        if(scripts!=absent)for(auto name:{"OnCreate","OnFire","OnHitBullet","OnHitFollower",
                                        "OnHitObstacle","OnDeath","OnDamage","OnTrackLoop","OnHeartbeat"}){
            auto ref=g.ref(scripts,name,false);
            if(!ref.empty())f.scripts[name]=std::move(ref);
        }
        // Give each track a real host object for OBJECT_SELF and DelayCommand.
        ObjectSpawn object;object.tag=f.track;object.kind=ObjectKind::Waypoint;object.active=false;
        f.id=game.add(std::move(object));
        game.get(f.id)->owner=Campaign::area;
        indices[f.id]=actors.size();
        f.sample(0);f.last=f.pos;
        actors.push_back(std::move(f));
    };
    add(player_row,false);
    for(auto row:enemy_rows)add(row,false);
    for(auto row:obstacles)add(row,true);
    auto cam=g.ref(player_row,"Camera",false);
    if(cam.empty())for(const auto& mesh:player().meshes)
        if(mesh.ref.find("camera")!=mesh.ref.npos){cam=mesh.ref;break;}
    cameraModel=motion::load_hook(db,cam,"camerahook",budget);
    ensure(motion::sample_hook(cameraModel,"",0,false,camera),"Missing minigame camera hook");
    if(!hud.race)for(auto& f:actors)if(!f.guns.empty()&&f.guns.front().speed>0){
        std::size_t count=&f==&player()?24:8;
        bolts.resize(bolts.size()+count);
        for(auto b=bolts.end()-static_cast<std::ptrdiff_t>(count);b!=bolts.end();++b)b->model=f.guns.front().model;
        if(&f!=&player())break;
    }
}

void Minigame::State::hit(Follower& f,int amount) {
    if(!f.hp||f.immune>0)return;
    const int initial=f.hp;
    f.hp=std::max(0,f.hp-std::clamp(amount,0,1000000));
    last_hp_change=f.hp-initial;
    if(f.hp&&amount>0){
        event(f,"OnDamage",last_shooter);
        f.immune=f.invincibility;
    }
    if(!f.hp){
        if(f.scripts.count("OnDeath"))event(f,"OnDeath",last_shooter);
        else sound(f.death);
    }
}

V Minigame::State::command(const ncs::Call& c){
    auto n=c.name.substr(5);
    auto& a=c.args;
    auto obj=[&](std::size_t i=0){return a.at(i).object;};
    auto num=[&](std::size_t i=0){return a.at(i).i;};
    auto fp=[&](std::size_t i=0){return a.at(i).f;};
    auto done=V::zero(c.result);
    auto f=a.empty()?find(c.self):find(obj());
    auto& pc=player();
    if(n=="GetPlayer")return V::obj(pc.id);
    if(n=="GetPlayerSpeed")return V::real(speed);
    if(n=="SetPlayerSpeed"){speed=std::max(0.f,fp());return done;}
    if(n=="GetPlayerMinSpeed")return V::real(minimum);
    if(n=="SetPlayerMinSpeed"){minimum=fp();return done;}
    if(n=="GetPlayerMaxSpeed")return V::real(maximum);
    if(n=="SetPlayerMaxSpeed"){maximum=fp();return done;}
    if(n=="GetPlayerAccelerationPerSecond")return V::real(acceleration);
    if(n=="SetPlayerAccelerationPerSecond"){acceleration=fp();return done;}
    if(n=="GetLateralAccelerationPerSecond")return V::real(lateral);
    if(n=="SetLateralAccelerationPerSecond"){lateral=fp();return done;}
    if(n=="GetPlayerInvincibility")return V::real(pc.invincibility);
    if(n=="SetPlayerInvincibility"){pc.invincibility=fp();return done;}
    if(n=="GetPlayerOffset")return vector_value(offset);
    if(n=="SetPlayerOffset"){offset=position(a[0].v);return done;}
    if(n=="GetPlayerOrigin")return vector_value(pc.origin);
    if(n=="SetPlayerOrigin"){pc.origin=position(a[0].v);return done;}
    if(n=="GetPlayerTunnelPos")return vector_value(positive);
    if(n=="GetPlayerTunnelNeg")return vector_value(negative);
    if(n=="GetPlayerTunnelInfinite")return vector_value(infinite);
    if(n=="SetPlayerTunnelPos"){positive=position(a[0].v);return done;}
    if(n=="SetPlayerTunnelNeg"){negative=position(a[0].v);return done;}
    if(n=="SetPlayerTunnelInfinite"){infinite=position(a[0].v);return done;}
    if(n=="SetSpeedBlurEffect"){blur=num()!=0;blur_ratio=fp(1);return done;}
    if(n=="GetCameraNearClip")return V::real(hud.near_clip);
    if(n=="GetCameraFarClip")return V::real(hud.far_clip);
    if(n=="SetCameraClip"){hud.near_clip=fp();hud.far_clip=fp(1);return done;}
    if(n=="GetEnemyCount")return V::integer(static_cast<int>(enemies));
    if(n=="GetObstacleCount")return V::integer(static_cast<int>(actors.size()-enemies-1));
    if(n=="GetEnemy"||n=="GetObstacle"){
        auto index=static_cast<unsigned>(num());
        if(n=="GetEnemy")return V::obj(index<enemies?actors[1+index].id:0);
        return V::obj(index<actors.size()-enemies-1?actors[1+enemies+index].id:0);
    }
    if(n=="GetLastFollowerHit")return V::obj(last_follower);
    if(n=="GetLastObstacleHit")return V::obj(last_obstacle);
    if(n=="GetLastBulletHitDamage")return V::integer(last_damage);
    if(n=="GetLastBulletHitTarget")return V::integer(last_target);
    if(n=="GetLastBulletHitShooter")return V::obj(last_shooter);
    if(n=="GetLastHPChange")return V::integer(last_hp_change);
    if(n=="GetObjectByName"){
        auto key=lower(a.at(0).s);
        for(auto& other:actors)if(other.track==key)return V::obj(other.id);
        return V::obj(0);
    }
    if(!f)return done;
    if(n=="GetObjectName")return V::string(f->track);
    if(n=="GetPosition")return vector_value(f->pos);
    if(n=="IsPlayer")return V::integer(f==&pc);
    if(n=="IsFollower")return V::integer(!f->obstacle);
    if(n=="IsEnemy")return V::integer(f!=&pc&&!f->obstacle);
    if(n=="IsTrigger")return V::integer(f->trigger);
    if(n=="IsObstacle")return V::integer(f->obstacle);
    if(n=="GetSphereRadius")return V::real(f->radius);
    if(n=="SetSphereRadius"){f->radius=fp(1);return done;}
    if(n=="GetNumLoops")return V::integer(f->loops);
    if(n=="SetNumLoops"){f->loops=num(1);return done;}
    if(n=="GetHitPoints")return V::integer(f->hp);
    if(n=="GetMaxHitPoints")return V::integer(f->max_hp);
    if(n=="SetFollowerHitPoints"){f->hp=std::max(0,num(1));return done;}
    if(n=="SetMaxHitPoints"){f->max_hp=std::max(0,num(1));return done;}
    if(n=="GetIsInvulnerable")return V::integer(f->immune>0);
    if(n=="StartInvulnerability"){f->immune=f->invincibility;return done;}
    if(n=="AdjustFollowerHitPoints"){
        auto value=std::clamp(num(1),-1000000,1000000);
        if(value<0)hit(*f,-value);
        else if(num(2)>0)f->hp=value;
        else f->hp=static_cast<int>(std::min<long long>(f->max_hp,static_cast<long long>(f->hp)+value));
        return V::integer(f->hp);
    }
    if(n=="OnDeath"){f->hp=0;sound(f->death);return done;}
    if(n=="OnDamage"){
        if(f==&pc)flash=.16f;
        f->clips.push_back({"damage",clock,false});
        return done;
    }
    if(n=="GetGunBankCount")return V::integer(static_cast<int>(f->guns.size()));
    if(n.starts_with("GetGunBank")&&static_cast<unsigned>(num(1))<f->guns.size()){
        auto& gun=f->guns[num(1)];
        if(n=="GetGunBankBulletModel")return V::string(gun.model);
        if(n=="GetGunBankGunModel")return V::string(gun.gun);
        if(n=="GetGunBankDamage")return V::integer(gun.damage);
        if(n=="GetGunBankTimeBetweenShots")return V::real(gun.delay);
        if(n=="GetGunBankLifespan")return V::real(gun.life);
        if(n=="GetGunBankSpeed")return V::real(gun.speed);
        if(n=="GetGunBankTarget")return V::integer(gun.target);
        if(n=="GetGunBankHorizontalSpread")return V::real(gun.horizontal);
        if(n=="GetGunBankVerticalSpread")return V::real(gun.vertical);
        if(n=="GetGunBankSensingRadius")return V::real(gun.radius);
        if(n=="GetGunBankInaccuracy")return V::real(gun.inaccuracy);
    }
    if(n=="PlayAnimation"||n=="RemoveAnimation"){
        auto name=lower(a.at(1).s);
        auto& clips=f->clips;
        if(n=="RemoveAnimation"){
            std::erase_if(clips,[&](const Clip& old){return old.name==name;});
        } else {
            // Retain play order so newer clips override overlapping tracks.
            if(!num(3))std::erase_if(clips,[&](const Clip& old){return old.name==name;});
            while(clips.size()>=48)clips.pop_front();
            clips.push_back({name,clock,num(2)!=0});
        }
        return done;
    }
    ++game.missing[std::string(c.name)];
    return done;
}

void Minigame::State::shoot(Follower& f,Gun& gun,P direction) {
    auto empty=std::find_if(bolts.begin(),bolts.end(),[&](const Bolt& b){return b.remaining<=0&&b.model==gun.model;});
    if(empty==bolts.end())return;
    auto& b=*empty;
    b.shooter=f.id;b.remaining=gun.life;b.damage=gun.damage;b.target=gun.target;
    b.pos=f.pos+rotate(gun.muzzle,f.yaw,f.pitch);
    b.velocity=unit(direction)*gun.speed;b.sound=gun.hit;
    gun.cooldown=std::max(.01f,gun.delay);
    sound(gun.fire);event(f,"OnFire");
}
void Minigame::State::fly(float dt) {
    for(auto& shot:bolts)if(shot.remaining>0){
        auto previous=shot.pos;
        shot.pos=previous+shot.velocity*std::min(shot.remaining,dt);
        shot.remaining-=dt;
        const bool from_pc=shot.shooter==player().id;
        for(std::size_t i=from_pc?1:0;i<=(from_pc?enemies:0);++i){
            auto& f=actors[i];
            if(f.hp==0||f.immune>0)continue;
            auto offset_target=i==0?target_offset:P{};
            if(segment_distance2(previous-f.last-offset_target,shot.pos-f.pos-offset_target)>f.radius*f.radius)continue;
            last_shooter=shot.shooter;
            last_damage=shot.damage;last_target=shot.target;
            sound(shot.sound);
            event(f,"OnHitBullet",shot.shooter);
            hit(f,shot.damage);
            if(from_pc)notice(f.hp?"Hit":"Fighter destroyed");
            shot.remaining=0;
            break;
        }
    }
}
void Minigame::State::race(float dt,float control,bool fire) {
    auto& pc=player();
    if(fire&&!finished)event(pc,"OnFire");
    if(maximum>0)speed=std::min(maximum,std::max(0.f,speed+dt*acceleration));
    else speed=approach(speed,0,std::abs(acceleration)*dt);
    sideways=approach(sideways,travel*control,dt*std::max(0.f,lateral));
    float requested=offset.x+sideways*dt;
    offset.x=std::clamp(requested,std::min(negative.x,positive.x),std::max(negative.x,positive.x));
    if(requested!=offset.x)sideways=0;
    // The PC track is authored at the default movement rate. Its actual
    // length need not divide exactly by its keyframe duration.
    pc.sample(dt*speed/std::max(1.f,travel),offset);
    if(finished)return;
    for(std::size_t i=1;i<actors.size();++i){
        auto& other=actors[i];
        if(!other.hp)continue;
        const bool contact=other.obstacle?other.touches(pc.pos,pc.radius):
            length(other.pos-pc.pos)<=other.radius+pc.radius;
        if(contact&&!other.contact){
            if(other.obstacle){
                last_obstacle=other.id;
                event(pc,"OnHitObstacle",other.id);
                notice("Collision");
            } else {
                last_follower=other.id;
                event(pc,"OnHitFollower",other.id);
                if(!other.hp)notice("Boost");
            }
            event(other,"OnHitFollower",pc.id);
        }
        other.contact=contact;
    }
}
void Minigame::State::turret(float dt,float x,float y,bool fire) {
    auto& pc=player();
    offset.x=std::clamp(offset.x+y*travel*dt,negative.x,positive.x);
    offset.z=std::remainder(offset.z-x*travel*dt,360.f);
    pc.yaw=-offset.z*rad;
    pc.pitch=offset.x*rad;
    pc.front=rotate(axis(camera,2)*-1,pc.yaw,pc.pitch);
    for(std::size_t i=1;i<=enemies;++i){
        auto& f=actors[i];
        if(f.hp<=0)continue;
        f.sample(dt);
        P diff=pc.pos+target_offset-f.pos;
        for(auto& gun:f.guns) {
            if(gun.cooldown>0||length(diff)>gun.radius)continue;
            auto heading=std::atan2(diff.x,diff.y);
            auto pitch=std::atan2(diff.z,std::hypot(diff.x,diff.y));
            if(std::abs(std::remainder(heading-f.yaw,6.2831853f))>gun.horizontal*rad||
               std::abs(pitch-f.pitch)>gun.vertical*rad)continue;
            auto scatter=[&](){return std::uniform_real_distribution<float>(-1,1)(game.rng)*gun.inaccuracy;};
            shoot(f,gun,unit(diff)+P{scatter(),scatter(),scatter()});
        }
    }
    if(fire&&pc.hp>0)for(auto& gun:pc.guns)if(gun.cooldown<=0)shoot(pc,gun,pc.front);
    fly(dt);
}


void Minigame::State::update_view(){
    auto& pc=player();
    pc.layers(clock,[this](const auto& name){return motion::duration(cameraModel,name);},cameraLayers);
    motion::sample_hook(cameraModel,cameraLayers,camera);
    P local=camera.point({});
    hud.eye=pc.pos+rotate(local,pc.yaw,pc.pitch);
    hud.aim=hud.eye+rotate(axis(camera,2)*-1,pc.yaw,pc.pitch);
    hud.up=rotate(axis(camera,1),pc.yaw,pc.pitch);
    hud.hp=pc.hp;hud.max_hp=pc.max_hp;
    hud.speed=speed;hud.max_speed=maximum;
    hud.message.clear();
    if(hud.race){
        const int old=hud.gear;
        hud.gear=game.story.numbers["min_race_gear"];
        if(old<0&&hud.gear>=0)start=clock;
        if(hud.gear==6)finished=true;
        if(!finished&&start>=0)hud.seconds=clock-start;
        hud.progress=std::clamp(pc.pos.y/3800.f,0.f,1.f);
        if(hud.gear<0)hud.message=hud.gear<=-3?"3":hud.gear==-2?"2":"1";
        else if(finished)hud.message="Finish";
        else if(hud.gear==0)hud.message="Go! Press A";
        else if(hud.gear<5&&speed>=minimum)hud.message="Shift up";
        else if(clock<feedback_until)hud.message=feedback;
    } else {
        hud.seconds=clock;
        hud.targets.clear();
        for(std::size_t i=1;i<=enemies;++i)if(actors[i].hp>0)hud.targets.push_back(actors[i].pos);
        hud.enemies=static_cast<int>(hud.targets.size());
        hud.progress=enemies?1.f-static_cast<float>(hud.enemies)/static_cast<float>(enemies):0;
        if(!hud.enemies)hud.message="All fighters destroyed";
        else if(flash>0)hud.message="Taking fire";
        else if(clock<feedback_until)hud.message=feedback;
    }
}
void Minigame::open(Campaign& game){
    state_.reset();
    game.minigame_command={};
    auto& area=game.module;
    if(!area.has(area.area,2012))return;
    auto bytes=area.read(area.area,2012);
    Gff data(archive::view(bytes),"ARE V3.2");
    auto root=data.child("MiniGame");
    if(root==absent)return;
    auto state=std::make_shared<State>(game);
    state->load(data,root);
    game.minigame_command=[weak=std::weak_ptr<State>(state)](const ncs::Call& c){
        if(auto controller=weak.lock())return controller->command(c);
        return V::zero(c.result);
    };
    state_=state;
    for(auto& f:state->actors)state->event(f,"OnCreate");
    if(!state->hud.race)state->turret(0,0,0,false);
    state->update_view();
}
const MiniView& Minigame::view() const {
    static const MiniView empty;
    return state_?state_->hud:empty;
}
void Minigame::tick(float dt,float horizontal,float vertical,bool fire){
    auto state=state_;
    if(!state||state->game.busy()||!std::isfinite(dt)||dt<=0)return;
    auto& s=*state;
    bool down=fire&&!s.pressed;
    s.pressed=fire;
    float x=std::clamp(horizontal,-1.f,1.f),y=std::clamp(vertical,-1.f,1.f);
    // Swept projectile tests and short physics steps prevent fast crossings
    // from tunnelling through pads and collision hulls at low frame rates.
    dt=std::min(dt,.25f);
    int steps=std::max(1,static_cast<int>(std::ceil(dt*120)));
    dt/=static_cast<float>(steps);
    for(int step=0;step<steps&&!s.game.busy();++step){
        s.clock+=dt;
        s.flash=std::max(0.f,s.flash-dt);
        for(auto& actor:s.actors){
            actor.immune=std::max(0.f,actor.immune-dt);
            for(auto& gun:actor.guns)gun.cooldown=std::max(0.f,gun.cooldown-dt);
        }
        if(s.hud.race)s.race(dt,x,down&&step==0);
        else s.turret(dt,x,y,fire);
        if(s.clock>=s.next_heartbeat) {
            s.next_heartbeat=s.clock+1.f/30;
            for(auto& actor:s.actors)if(actor.hp>0){
                if(auto entity=s.game.get(actor.id))entity->pose={actor.pos.x,actor.pos.y,actor.pos.z,
                                                                  actor.front.x,actor.front.y,actor.front.z};
                s.event(actor,"OnHeartbeat");
            }
        }
        s.update_view();
    }
}
void Minigame::append(Geometry& geometry){
    auto state=state_;
    if(!state)return;
    auto& db=*state->game.db;
    std::vector<std::pair<ModelSpec,Instance>> models;
    auto append=[&](const std::string& model,std::size_t& slot){
        slot=no_instance;
        if(!db.has(model,2002)||!db.has(model,3008))return;
        slot=geometry.instances.size()+models.size();
        ModelSpec spec;spec.body=model;
        models.emplace_back(std::move(spec),Instance{});
    };
    for(auto& actor:state->actors)
        for(auto& model:actor.meshes)append(model.ref,model.instance);
    for(auto& shot:state->bolts)append(shot.model,shot.instance);
    append_models(geometry,db,models);
    pose(geometry);
}
void Minigame::pose(Geometry& geometry) const {
    auto state=state_;
    if(!state)return;
    for(auto& actor:state->actors)for(auto& model:actor.meshes) {
        if(model.instance>=geometry.instances.size())continue;
        auto& inst=geometry.instances[model.instance];
        inst.visible=actor.hp>0;
        inst.yaw=model.rotating?actor.yaw:0;
        inst.pitch=model.rotating?actor.pitch:0;
        inst.origin=actor.pos+rotate(model.mount,inst.yaw,inst.pitch);
        inst.clip.clear();inst.clipTime=-1;
        if(&actor==&state->player()&&state->hud.race){
            if(model.ref=="v_superbike")inst.roll=-state->sideways*.0015f;
            if(model.ref=="lmg_distort")inst.visible=state->blur&&state->blur_ratio>0;
        }
        if(model.instance>=geometry.rigs.size())continue;
        auto& motion=geometry.rigs[model.instance].motion;
        if(!motion)continue;
        actor.layers(state->clock,[&](const auto& name){return motion->duration(name);},inst.layers);
    }
    for(auto& shot:state->bolts)if(shot.instance<geometry.instances.size()) {
        auto& inst=geometry.instances[shot.instance];
        inst.visible=shot.remaining>0;
        inst.origin=shot.pos;
        inst.yaw=std::atan2(shot.velocity.x,shot.velocity.y);
        inst.pitch=std::atan2(shot.velocity.z,std::hypot(shot.velocity.x,shot.velocity.y));
    }
}
} // namespace k1
