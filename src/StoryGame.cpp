// SPDX-License-Identifier: GPL-3.0-or-later
#include "StoryGame.hpp"
#include "StoryData.hpp"
#include "Navigation.hpp"
#include "ActorModel.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace saga {
namespace {
using std::string;
using std::to_string;
namespace fs=std::filesystem;
using Inventory=std::map<string,int>;
constexpr float tau=6.283185307f;
// A second, independent scene can remain resident behind the far plane.
// Moving in Z preserves the flat navigation coordinates and door bearings.
constexpr float apartmentZ=9000.f;
constexpr auto trask="end_trask01",carth="end_carth001",panel="end_securitycomp";
constexpr auto droid="end_damagedroid",pod="end_pod",apartment="tar02_carth022";
constexpr auto med="g_i_medeqpmnt01",frag="g_w_fraggren01",parts="g_i_parts01",spikes="g_i_progspike01";
constexpr auto pistol="g_w_blstrpstl001",rifle="g_w_blstrrfl001",sword="g_w_shortswrd01",armor="g_a_class4001";
constexpr auto longSword="g_w_lngswrd01",ion="g_w_ionblstr01",vibro="g_w_vbroshort09";
constexpr auto classes=std::array<const char*,3>{"Soldier","Scout","Scoundrel"};
string lower(string text) {for(auto& c:text)if(c>='A' && c<='Z')c=char(c+32);return text;}
Vec3 sub(Vec3 a,Vec3 b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
Vec3 add(Vec3 a,Vec3 b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
float length(Vec3 a){return std::sqrt(a.x*a.x+a.y*a.y+a.z*a.z);}
float dist(Vec3 a,Vec3 b){return length(sub(a,b));}
float yawTo(Vec3 p,Vec3 target){return std::atan2(target.x-p.x,target.y-p.y);}
Vec3 feet(const RoomWalker& w){return sub(w.eye(),{0,0,1.62f});}
int count(const Inventory& items,const string& id) {
    auto i=items.find(id);return i==items.end()?0:i->second;
}
struct Beat {
    const char* id;const char* task;
    const char* talk="";int entry=0;
    std::vector<string> enemies{};
    float range=2.75f;
};
// Object keys are module + GIT list type + list index. The original modules
// control placement, combatants, inventory, conversations and responses.
// This authored sequence implements the opening while script VM work continues.
const std::vector<Beat> beats={
    {"ap0","Collect your equipment from the footlocker",trask,44},
    {"ad5","Use Trask's override to leave the quarters",trask,32},
    {"ad4","Ask Trask to bypass the security lock","end_room3",4},
    {"ac8","Repel the boarding party",trask,16,{"ac8","ac7"}},
    {"ad0","Open the hatch to the supply bay"},
    {"ac22","Clear the supply bay","",0,{"ac22","ac23"}},
    {"ap7","Recover armor and grenades from the footlocker"},
    {"ad13","Open the passage to the central junction"},
    {"ac17","Help the Republic soldiers at the junction","",0,{"ac17","ac13","ac14","ac15","ac16","ar3","ar4"}},
    {"ad12","Reach the bridge approach","end_cut04",0},
    {"ac3","Search the fallen Jedi"},
    {"ad7","Open the bridge blast door",trask,4},
    {"ac4","Defend the bridge",trask,1,{"ac4","ac5","ar5","ar6"}},
    {"ad11","Level up at the bridge exit"},
    {"ad14","Investigate the corridor with Trask","end_cut01",1},
    {"ad8","Leave for the starboard section",carth,6},
    {"bc7","Get past the starboard patrol","",0,{"bc7"}},
    {"bd4","Open the transport bay hatch"},
    {"bc8","Defeat the guard detail",carth,3,{"bc8","bc9"}},
    {"bp1","Recover parts and computer spikes"},
    {"bp0","Use the panel or droid, or breach the center hatch"},
    {"bc1","Clear the transport bay","",0,{"bc1","bc2","bc3","bc4","bc5"}},
    {"bd0","Open the door to the escape pods"},
    {"bc0","Speak to Carth Onasi",carth,1},
    {"bp3","Board the last escape pod",pod,0},
    {"cc0","Speak to Carth in the hideout",apartment,0},
    {"cd1","Check the apartment exit to the Upper City"}
};
constexpr int breach=20,squad=21,evac=24,hideout=25,last=26;
// Blaster tracers use small crossed strips in the room's depth pass.
// One transform per shot keeps the target fixed if the camera turns.
struct Shot {
    Vec3 from{},to{};
    float time{},flight{};
    void fire(Vec3 a, Vec3 b) {
        from=a;to=b;time=0;
        flight=std::clamp(dist(a,b)/47.f,.095f,.29f);
    }
    ActorState sample() const {
        ActorState state;
        state.visible=time<flight;
        if(!state.visible)return state;
        const float t=(time/flight)*.94f+.03f;
        state.turn=yawTo(from,to);
        state.offset={from.x+(to.x-from.x)*t,from.y+(to.y-from.y)*t,from.z+(to.z-from.z)*t};
        return state;
    }
};
RoomPart tracer(int id,unsigned color){
    RoomPart part;part.actor=id;
    for(int side=0;side<2;++side){
        for(int end=0;end<2;++end)for(int edge=-1;edge<=1;++edge) {
            const float size=.034f*static_cast<float>(edge);
            const Vec3 p{side?size:0.f,end?.27f:-.27f,side?0.f:size};
            part.vertices.push_back({p,{0,0,1},0,0,edge?color:0xffffffu,14.f});
        }
        for(unsigned offset=0;offset<2;++offset){
            auto a=static_cast<unsigned>(side*6)+offset;
            part.indices.insert(part.indices.end(),{a,a+1,a+3,a+1,a+4,a+3});
        }
    }
    return part;
}
struct Record {
    int step{},role{},hp{},maxHp{},xp{},level=1,bonus{},kills{};
    string weapon="-";
    Inventory items;
    std::set<string> opened;
    Vec3 point{};float yaw{};
};
unsigned hashSave(const string& raw){
    unsigned v=2166136261u;for(auto c:raw)v=(v^static_cast<unsigned char>(c))*16777619u;return v;
}
string encode(const Record& s){
    std::ostringstream o;
    o<<std::setprecision(9)<<"K1G2 "<<s.step<<' '<<s.role<<' '<<s.hp<<' '<<s.maxHp<<' '
     <<s.xp<<' '<<s.level<<' '<<s.bonus<<' '<<s.kills<<' '<<s.weapon<<' '
     <<s.point.x<<' '<<s.point.y<<' '<<s.point.z<<' '<<s.yaw<<' '<<s.items.size();
    for(const auto& it:s.items)o<<' '<<it.first<<' '<<it.second;
    o<<' '<<s.opened.size();
    for(const auto& id:s.opened)o<<' '<<id;
    return o.str()+"\n"+to_string(hashSave(o.str()))+"\n";
}
bool decode(const fs::path& file,Record& dest){
    std::ifstream f(file,std::ios::binary|std::ios::ate);
    if(!f || f.tellg()<0 || f.tellg()>65536)return false;
    f.seekg(0);string raw,tag;unsigned sum{},n{};
    if(!std::getline(f,raw) || !(f>>sum) || hashSave(raw)!=sum)return false;
    Record s;std::istringstream data(raw);
    if(!(data>>tag>>s.step>>s.role>>s.hp>>s.maxHp>>s.xp>>s.level>>s.bonus>>s.kills
         >>s.weapon>>s.point.x>>s.point.y>>s.point.z>>s.yaw>>n) || tag!="K1G2" ||
         n>512 || s.role<0 || s.role>2 || s.step<0 || s.step>last ||
         s.hp<1 || s.hp>s.maxHp || s.maxHp>500 || s.level<1 || s.level>2 ||
         s.bonus<0 || s.bonus>3 || s.kills<0 || s.kills>500 || s.xp<0 || s.xp>50000 ||
         !std::isfinite(s.yaw) || !std::isfinite(length(s.point)) ||
         ((s.point.z>1000)!=(s.step>=hideout)))return false;
    for(unsigned i=0;i<n;++i) {
        int qty{};
        if(!(data>>tag>>qty) || tag.size()>48 || qty<0 || qty>10000)return false;
        s.items[tag]=qty;
    }
    if(!(data>>n) || n>512)return false;
    for(unsigned i=0;i<n;++i){if(!(data>>tag) || tag.size()>48)return false;s.opened.insert(tag);}
    if(s.weapon!="-" && !count(s.items,s.weapon))return false;
    dest=std::move(s);return true;
}
bool writeSlot(const fs::path& root,const Record& r) {
    if(root.empty())return true;
    const auto temp=root/"K1.pending", save=root/"K1.checkpoint", old=root/"K1.previous";
    std::ofstream stream(temp,std::ios::binary|std::ios::trunc);
    stream<<encode(r);stream.close();if(!stream)return false;
    std::error_code ec;
    Record checked;
    if(!decode(temp,checked))return false;
    if(decode(save,checked)){
        fs::remove(old,ec);ec.clear();
        fs::rename(save,old,ec);if(ec)return false;
    } else fs::remove(save,ec);
    fs::rename(temp,save,ec);return !ec;
}
}

struct StoryGame::Impl {
    enum class Mode { Home,Create,Playing,Talk,Pause,Gear,Journal,Level,Defeat,End };
    Mode mode=Mode::Home;
    fs::path root;
    StoryData data;
    Navigation nav;
    Record s,checkpoint;
    bool saved{},leaving{},hasDroid{},shields{},patrol{},attacking{},hacking{};
    StoryHud ui;
    string effect,movie,conversation,feedback,goal,selectedEnemy;
    StoryLine line;
    int selected{},random=37,attackMode{};
    float fade{},recovery{},enemyTimer{},stepTime{},refresh{},hitTime{},moving{};
    Vec3 companion{},aim{},guideTarget{};
    std::vector<Vec3> route,trail;
    std::vector<string> weapons,ids;
    std::map<string,Vec3> position;
    std::map<string,int> enemyHp;
    std::vector<ActorState> states;
    std::array<Shot,3> tracers{};
    const Beat& beat() const{return beats[static_cast<std::size_t>(s.step)];}
    const StoryObject& obj(const string& id) const{return data.objects.at(id);}
    string itemName(const string& id) const {
        if(id=="-")return "Unarmed";
        auto it=data.items.find(id);
        return it==data.items.end() || it->second.empty()?id:it->second;
    }
    int have(const string& key) const{return count(s.items,key);}
    bool withTrask() const{return s.step<15;}
    bool battle() const{return !enemyHp.empty();}
    bool melee() const{return s.weapon==sword || s.weapon==longSword || s.weapon==vibro;}
    float range() const{return melee()?2.5f:14.f;}
    void message(string text,string sound=""){
        feedback=std::move(text);fade=3.8f;
        if(!sound.empty())effect=std::move(sound);
    }
    void show(Mode m){mode=m;selected=0;}
    void face(RoomWalker& w,Vec3 p,float pitch=0){
        if(dist(feet(w),p)>.08f)w.place(feet(w),yawTo(feet(w),p),pitch);
    }
    void save(RoomWalker& w){
        s.point=feet(w);s.yaw=w.yaw();checkpoint=s;saved=true;
        if(!writeSlot(root,s))message("Could not write save. Check free space.");
    }
    void loot(const string& id){
        if(!s.opened.insert(id).second)return;
        const auto& items=obj(id).loot;
        for(const auto& it:items)s.items[it.first]+=it.second;
        string what;
        for(const auto& it:items){
            if(what.size()>50){what+="  + more";break;}
            if(!what.empty())what+="   /   ";
            what+=itemName(it.first)+(it.second>1?" x"+to_string(it.second):"");
        }
        message(what.empty()?"Container empty":what,"loot");
    }
    void beginBeat(RoomWalker& w,bool persist=true) {
        show(Mode::Playing);
        line={};tracers={};conversation.clear();route.clear();goal.clear();refresh=0;
        selectedEnemy.clear();enemyHp.clear();attacking=false;attackMode=0;recovery=0;
        enemyTimer=2.1f;moving=0;hitTime=0;patrol=hacking=false;shields=s.opened.count("shields")!=0;
        for(auto& id:beat().enemies){
            enemyHp[id]=std::clamp(obj(id).hp,1,100);
            position[id]=obj(id).pos;
        }
        if(!enemyHp.empty())selectedEnemy=beat().id;
        if(persist)save(w);
    }
    void speak(const string& name,int idx) {
        conversation=name;
        line=data.line(name,idx,lower(classes[s.role]),have(parts),have(spikes),shields,patrol);
        show(Mode::Talk);
        if(line.script=="k_pend_droid12" && !patrol && have(parts)>=2){patrol=true;s.items[parts]-=2;effect="droid";}
        if(line.script=="k_pend_droid13" && !shields && have(parts)>=2){shields=true;s.opened.insert("shields");s.items[parts]-=2;effect="droid";}
        if(line.script=="k_act_com32" && !hacking && have(spikes)>=2){hacking=true;s.items[spikes]-=2;effect="hack";}
        if(name==droid)line=data.line(name,idx,lower(classes[s.role]),have(parts),have(spikes),shields,patrol);
    }
    void advance(RoomWalker& w){
        line={};
        if(s.step==last){show(Mode::End);return;}
        ++s.step;
        beginBeat(w);
    }
    void finish(RoomWalker& w){
        if(*beat().talk)speak(beat().talk,beat().entry);
        else advance(w);
    }
    void answer(RoomWalker& w){
        StoryChoice reply;
        if(!line.choices.empty())reply=line.choices.at(static_cast<std::size_t>(selected));
        if(reply.next>=0){speak(conversation,reply.next);return;}
        line={};
        if(conversation==pod) {
            if(reply.script!="k_pend_pod01"){show(Mode::Playing);return;}
            movie="escape";
            const auto to=nav.nearest({91.217f,143.532f,apartmentZ});
            if(!w.place(to,yawTo(to,obj("cc0").pos)))throw std::runtime_error("Invalid hideout entry");
            s.hp=s.maxHp;trail={to};advance(w);speak(apartment,0);return;
        }
        if(conversation==droid || conversation==panel){
            if(patrol || hacking){
                if(patrol){hasDroid=true;s.opened.insert("patrol");
                    companion=obj("bc6").pos;trail={feet(w)};}
                if(hacking){
                    message("Conduit overloaded. Transport bay cleared.","grenade");
                    s.xp+=250;s.step=squad;
                    loot("bc5");effect="grenade";
                }
                advance(w);
            }else show(Mode::Playing);
            return;
        }
        if(conversation==trask && s.step==0 && s.weapon=="-"){
            beginBeat(w);return;
        }
        if(conversation=="end_cut04"){effect="saber";}
        if(s.step==14)effect="door";
        advance(w);
    }
    void start(RoomWalker& w,int role){
        s={};s.role=role;s.hp=s.maxHp=role==0?28:role==1?24:22;
        for(const auto& kv:data.objects)position[kv.first]=kv.second.pos;
        hasDroid=false;feedback.clear();fade=0;
        w.restart();
        auto start=nav.nearest({15.425f,20.122f,-1.275f});
        w.place(start,1.57f);
        companion=nav.nearest(add(feet(w),{2.5f,.25f,0}));
        trail={feet(w)};face(w,companion,-.05f);
        beginBeat(w,false);
        movie="intro";speak(trask,55);
    }
    void resume(RoomWalker& w) {
        if(!saved || !w.place(checkpoint.point,checkpoint.yaw)){
            message("Invalid checkpoint. Start a new game.");saved=false;show(Mode::Home);return;
        }
        s=checkpoint;fade=0;feedback.clear();
        hasDroid=s.opened.count("patrol")!=0;
        for(const auto& kv:data.objects)position[kv.first]=kv.second.pos;
        trail={feet(w)};
        companion=nav.nearest(add(feet(w),{-1.f,-1.f,0}));
        beginBeat(w,false);message("Checkpoint restored");
    }
    bool closed(const string& id) const {
        if(id=="ad10" || id=="bd2")return false;
        if(id=="ad6")return s.step!=14 || mode!=Mode::Talk;
        if(id=="bd1")return s.step<=breach;
        for(int i=0;i<=last;++i)if(id==beats[static_cast<std::size_t>(i)].id)
            return s.step<i || (s.step==i && mode!=Mode::Talk);
        return true;
    }
    bool blocked(Vec3 p) const {
        for(const auto& id:ids){
            const auto& door=obj(id);
            if(door.kind!="door" || !closed(id))continue;
            const auto d=sub(p,door.pos);
            if(std::abs(d.z)>1 || std::abs(d.x)>2.4f || std::abs(d.y)>2.4f)continue;
            const float sn=std::sin(door.yaw),cs=std::cos(door.yaw);
            if(std::abs(d.x*sn+d.y*cs)<.45f && std::abs(d.x*cs-d.y*sn)<2.25f)return true;
        }
        return false;
    }
    void actors(Vec3 player){
        for(std::size_t j=0;j<tracers.size();++j)states[ids.size()+j]=tracers[j].sample();
        for(std::size_t i=0;i<ids.size();++i) {
            auto& state=states[i];state={};
            const auto& id=ids[i];const auto& a=obj(id);
            if((a.pos.z>1000)!=(s.step>=hideout)){state.visible=false;continue;}
            auto p=a.pos;
            if(a.kind=="door")state.visible=closed(id);
            const bool isTrask=a.model=="trask" || a.model=="trask_run" || a.model=="trask_attack";
            if(isTrask) {
                const bool running=moving>0 && mode==Mode::Playing;
                state.visible=withTrask() && a.model==(running?"trask_run":attacking?"trask_attack":"trask");
                p=companion;
                if(attacking && !running && recovery>1.46f)state.flash=-.55f;
            }
            if(id=="ac2" || id=="ac3")state.visible=s.step<=9;
            if(id=="jedi_fallen")state.visible=s.step>=10;
            if(id==selectedEnemy && hitTime>0)state.flash=hitTime*4;
            else if(id==selectedEnemy && enemyTimer>2.58f)state.flash=-.65f;
            if(id=="ac6")state.visible=s.step==14 && mode==Mode::Talk;
            if(id=="bc6" && hasDroid && s.step==squad)p=companion;
            if(a.model=="sith" || a.model=="heavy"){
                state.visible=false;
                for(int j=s.step;j<=squad;++j){
                    const auto& list=beats[static_cast<std::size_t>(j)].enemies;
                    if(std::find(list.begin(),list.end(),id)!=list.end()) {
                        state.visible=j>s.step || enemyHp.count(id)!=0;break;
                    }
                }
                if(hacking && id[0]=='b')state.visible=false;
                p=position.at(id);
                if(hitTime>0 && id==selectedEnemy)p.z-=hitTime*.65f;
            }
            if(s.opened.count(id) && a.kind=="placeable" && a.model!="body" && a.model!="chest")state.visible=false;
            state.offset=sub(p,a.pos);
            if(isTrask || id=="bc0" || id=="cc0" || id=="bc6" || enemyHp.count(id))
                state.turn=yawTo(p,isTrask && attacking && moving<=0?aim:player)-a.yaw;
        }
    }
    string nearby(Vec3 p) const {
        const string id=beat().id;
        if(s.step==breach){
            string chosen;
            float best=2.9f;
            for(const auto* key:{"bp0","bc6","bd1"}){
                auto d=dist(p,obj(key).pos);
                if(d<best){best=d;chosen=key;}
            }
            return chosen;
        }
        if(!battle() && dist(p,obj(id).pos)<=beat().range)return id;
        for(const auto* key:{"ap8","ap9","ap12","ap58","cp1"}){
            if(!s.opened.count(key) && dist(p,obj(key).pos)<2.35f)return key;
        }
        return {};
    }
    void interact(RoomWalker& w,const string& id){
        if(id.empty()){message("Follow the waypoint or hold LT to approach.");return;}
        const auto& a=obj(id);face(w,a.pos,a.kind=="placeable"?-.28f:0);
        if(s.step==breach){
            if(id=="bc6")speak(droid,0);
            else if(id=="bp0")speak(panel,0);
            else{effect="door";advance(w);}
            return;
        }
        if(a.kind=="door")effect="door";
        if(id=="ad11"){show(Mode::Level);return;}
        if(!a.loot.empty())loot(id);
        if(id=="ap0"){
            s.weapon=s.role==0?rifle:pistol;
            ++s.items[s.weapon];++s.items[s.role==0?"g_i_adrnaline003":s.role==1?"g_i_adrnaline002":"g_i_secspike01"];
            if(s.role==1)++s.items["g_i_implant101"];
            if(s.role==2){++s.items[spikes];++s.items["g_i_belt010"];}
            message("Equipped "+itemName(s.weapon)+"   /   Y for equipment","equip");
        }
        if(id=="ap7")message("Armor equipped. RB throws a grenade in combat.","equip");
        if(id=="ad14"){
            companion=nav.nearest({41.7f,116.4f,0});
            face(w,companion);
        }
        if(id=="ad12")face(w,obj("ac2").pos);
        if(id=="ap0")face(w,companion,-.04f);
        if(id==beat().id)finish(w);
        else if(!battle())save(w);
    }
    void pickTarget(Vec3 p,bool next=false) {
        if(!battle())return;
        float closest=1.e9f;
        if(next) {
            auto it=enemyHp.upper_bound(selectedEnemy);
            selectedEnemy=(it==enemyHp.end()?enemyHp.begin():it)->first;
        }else for(const auto& pair:enemyHp){
            const float d=dist(p,position.at(pair.first));
            if(d<closest){selectedEnemy=pair.first;closest=d;}
        }
        refresh=0;route.clear();
    }
    void guidance(Vec3 p){
        const string id=battle()?selectedEnemy:beat().id;
        aim=position.at(id);
        if(id!=goal || refresh<=0 || dist(guideTarget,aim)>.7f){
            goal=id;guideTarget=aim;
            route=nav.route(p,aim);
            if(route.size()>1)route.erase(route.begin());
            refresh=.25f;
        }
        while(route.size()>1 && dist(route.front(),p)<.035f)route.erase(route.begin());
    }
    float remaining(Vec3 p) const {
        float forward=0;
        for(auto& v:route){forward+=dist(p,v);p=v;}
        return forward;
    }
    void move(RoomWalker& w,float dt,StoryInput in) {
        auto p=feet(w);
        guidance(p);
        const auto direct=dist(aim,p);
        const auto stop=battle()?range()*.71f:1.7f;
        const bool guided=in.guide || (attacking && battle() && in.x==0 && in.y==0 && remaining(p)<18);
        if(guided && !route.empty()){
            auto target=route.front();
            float d=dist(p,target);
            const bool close=remaining(p)<=stop && direct<stop+.45f && (!battle() || route.size()<=1 || remaining(p)<direct+.21f);
            auto angle=yawTo(p,close?aim:target);
            in.lookX=std::clamp(5.f*std::remainder(angle-w.yaw(),tau),-1.f,1.f);
            const bool low=obj(goal).kind=="placeable" || goal=="ac3";
            const float look=low && direct<4.f?-.46f:0.f;
            in.lookY=std::clamp(4.f*(look-w.pitch()),-1.f,1.f);
            in.x=in.y=0;
            if(!close && d>.0001f && dt>.00001f){
                const float rel=angle-w.yaw()-1.275f*dt*in.lookX;
                const float speed=(std::min)(1.f,d/(dt*(in.sprint?5.f:3.f)));
                in.x=std::sin(rel)*speed;in.y=std::cos(rel)*speed;
            }
        }
        w.step(dt,in.x,in.y,in.lookX,in.lookY,in.sprint);
        if(blocked(feet(w)) && !blocked(p)){w.place(p,w.yaw(),w.pitch());refresh=0;}
        const float walked=dist(p,feet(w));
        if(walked>.0001f){
            stepTime+=walked;moving=.095f;
            if(stepTime>1.38f){
                stepTime=0;if(effect.empty() && !attacking)effect="step"+to_string(1+(int(std::abs(p.x+p.y))%3));
            }
            if(trail.empty() || dist(p,trail.back())>.28f)trail.push_back(p);
            if(trail.size()>7){
                companion=trail.front();trail.erase(trail.begin());
            }
        }
    }
    int die(int sides){
        random=(random*109+89)%65521;
        return (random%sides)+1;
    }
    void heal() {
        const string kit=have(med)?med:"g_i_medeqpmnt02";
        if(!have(kit)){message("No medpacs left.","locked");return;}
        if(s.hp>=s.maxHp){message("Health is full.");return;}
        --s.items[kit];const int initial=s.hp;
        s.hp=(std::min)(s.maxHp,s.hp+(kit==med?12:21)+(s.role==1?5:0));
        message("Medpac  +"+to_string(s.hp-initial)+" HP","medpack");
    }
    void fight(RoomWalker& w,float dt,StoryInput in) {
        Vec3 p=feet(w);
        if(in.cycle || in.change)pickTarget(p,true);
        guidance(p);
        const auto metres=remaining(p);
        const auto distance=dist(p,aim);
        const bool clear=metres<distance+.42f;
        if(in.use || in.special){
            attacking=true;
            if(in.special && have(frag))attackMode=2;
            else if(in.special)message("No grenades in inventory.");
            if(!clear || metres>range())message("Closing on "+obj(selectedEnemy).name);
        }
        if(in.back){attacking=false;attackMode=0;message("Auto attack off");}
        recovery=(std::max)(0.f,recovery-dt);
        if(metres>16 || !clear)return;
        if(attacking && recovery<=0 && distance<=(attackMode==2?15:range())){
            face(w,aim,-.06f);
            const bool grenade=attackMode==2 && have(frag);
            const int roll=die(20);
            int damage=0;
            if(grenade){
                --s.items[frag];
                damage=17+die(6);
                for(auto& h:enemyHp)if(dist(aim,position.at(h.first))<6.5f)h.second-=damage;
                message("Frag grenade   /   "+to_string(damage)+" area damage","grenade");
            } else {
                const int bonus=(s.bonus==1?3:0)+(s.role==0?2:0)+(s.level-1)*2;
                int score=roll+(s.role==2?7:5)-(attackMode==1?3:0);
                if(roll!=1 && score>=10){
                    damage=die(melee()?8:6)+4+bonus+(attackMode==1?6:0);
                    if(s.weapon==longSword || s.weapon==rifle)damage+=2;
                    if(roll==20 || (s.role==2 && roll>=17))damage*=2;
                }
                const int assist=withTrask()?die(4):hasDroid && s.step==squad?8:0;
                const auto target=add(aim,{damage?0.f:.64f,0,1.23f});
                if(!melee()){
                    const float sn=std::sin(w.yaw()),cs=std::cos(w.yaw());
                    tracers[0].fire(add(p,{.29f*cs+.67f*sn,-.29f*sn+.67f*cs,1.37f}),target);
                }
                if(assist)tracers[1].fire(add(companion,{0,0,1.36f}),target);
                enemyHp[selectedEnemy]-=damage+assist;
                message("Roll "+to_string(roll)+"   /   "+(damage?to_string(damage)+" damage":"Miss")+
                        (assist?"   +   "+to_string(assist)+" support":""),melee()?"melee":"attack");
            }
            if(damage)hitTime=.22f;
            recovery=attackMode==1?2.5f:1.65f;attackMode=0;
            for(auto it=enemyHp.begin();it!=enemyHp.end();) {
                if(it->second>0){++it;continue;}
                if(!obj(it->first).loot.empty())loot(it->first);
                ++s.kills;s.xp+=50;
                it=enemyHp.erase(it);
            }
            if(!battle()){
                attacking=false;selectedEnemy.clear();tracers={};
                message("Area clear   /   "+to_string(s.xp)+" XP","quest");
                finish(w);return;
            }
            if(!enemyHp.count(selectedEnemy))pickTarget(p);
        }
        enemyTimer-=dt;
        if(enemyTimer<=0){
            enemyTimer=2.75f;
            const int defense=9+(have(armor)?3:0)+(s.bonus==2?2:0)+(s.role==2?1:0);
            const int roll=die(20);
            const bool hit=roll+4>=defense;
            const float side=hit?.09f:.7f;
            tracers[2].fire(add(position.at(selectedEnemy),{0,0,1.32f}),
                add(p,{side*std::cos(w.yaw()),-side*std::sin(w.yaw()),1.52f}));
            effect="enemy";
            if(hit){
                int damage=die(4)+1+(enemyHp.size()>3?1:0);
                if(hasDroid && s.step==squad)damage=(std::max)(0,damage-(s.opened.count("shields")?4:2));
                s.hp=(std::max)(0,s.hp-damage);
                message("Incoming hit   /   -"+to_string(damage)+" HP","hurt");
                if(s.hp==0){show(Mode::Defeat);effect="death";}
            }else message("Incoming shot missed");
        }
    }
    void buttons(RoomWalker& w,StoryInput in){
        if(mode==Mode::Playing)return;
        const int n=static_cast<int>(ui.choices.size());
        if(in.change && n>0) {
            selected=(selected+n+(in.change>0?1:-1))%n;
            if(mode!=Mode::Talk)effect="select";
        }
        if(in.back || in.menu){
            if(mode==Mode::Gear || mode==Mode::Journal || mode==Mode::End){show(Mode::Pause);return;}
            if(mode==Mode::Pause || mode==Mode::Level){show(Mode::Playing);return;}
            if(mode==Mode::Create || mode==Mode::Defeat){show(Mode::Home);return;}
            if(mode==Mode::Home){leaving=true;return;}
        }
        if(!in.use)return;
        switch(mode) {
        case Mode::Home:
            if(saved && selected==0)resume(w);
            else if(selected==(saved?1:0))show(Mode::Create);
            else leaving=true;
            break;
        case Mode::Create:start(w,selected);break;
        case Mode::Talk:answer(w);break;
        case Mode::Pause:
            if(selected==0)show(Mode::Playing);
            else if(selected==1)show(Mode::Gear);
            else if(selected==2)show(Mode::Journal);
            else if(selected==3){
                if(battle()){
                    attacking=true;attackMode=1;
                    message("Power attack queued.");
                }else{
                    save(w);
                    if(feedback.find("Could not write")==string::npos)message("Game saved.","select");
                }
                show(Mode::Playing);
            }
            else if(selected==4)resume(w);
            else leaving=true;
            break;
        case Mode::Gear:
            if(static_cast<std::size_t>(selected)<weapons.size()) {
                s.weapon=weapons[selected];message(itemName(s.weapon)+" equipped","equip");
            }
            show(Mode::Playing);break;
        case Mode::Level:
            s.level=2;s.bonus=selected+1;s.maxHp+=selected==2?17:9;s.hp=s.maxHp;
            s.xp=(std::max)(1000,s.xp);
            message("Level 2   /   Health restored","level");advance(w);break;
        case Mode::Journal:show(Mode::Pause);break;
        case Mode::Defeat:
            if(selected==0)resume(w);
            else leaving=true;
            break;
        case Mode::End:
            if(selected==0)show(Mode::Playing);
            else if(selected==1)show(Mode::Create);
            else leaving=true;
            break;
        default:break;
        }
    }
    string prompt(const string& id) const {
        if(id.empty())return "Hold LT to approach";
        if(id=="bd1")return "A   Breach hatch and fight";
        if(id=="ad11")return "A   Level up";
        if(id=="cd1")return "A   Check the exit";
        if(id=="ap0")return "A   Take and equip gear";
        if(id=="bc0" || id=="cc0")return "A   Talk to Carth";
        if(id=="bc6")return "A   Repair combat droid";
        if(id=="bp0")return "A   Access security panel";
        if(id=="bp3")return "A   Inspect escape pod";
        if(id=="ac3")return "A   Search remains";
        if(obj(id).kind=="door")return "A   Open "+obj(id).name;
        return "A   Search "+obj(id).name;
    }
    void draw(const RoomWalker& w) {
        ui={};
        auto& h=ui;
        h.area=s.step>=hideout?"Taris   /   Hideout":s.step>=16?"Endar Spire   /   Starboard":"Endar Spire   /   Command";
        h.player=classes[s.role];h.health=s.hp;h.maxHealth=s.maxHp;h.level=s.level;
        h.companion=withTrask()?"Trask Ulgo":hasDroid && s.step==squad?"Combat droid":
                    s.step>hideout?"Carth Onasi":"";
        h.objective=beat().task;
        h.medpacks=have(med)+have("g_i_medeqpmnt02");h.grenades=have(frag);
        h.selected=selected;
        h.feedback=fade>0?feedback:"";
        h.controls="D-pad   Select     A   Confirm     B   Back";
        switch(mode){
        case Mode::Home:
            h.title="Knights of the Old Republic";
            h.body="Prologue    /    Endar Spire to the Taris hideout";
            if(saved)h.choices.push_back("Continue    /    "+string(classes[checkpoint.role])+
                               "    /    "+(checkpoint.step>=hideout?"Taris":"Endar Spire"));
            h.choices.push_back("New game");h.choices.push_back("Return to Meridian");break;
        case Mode::Create:
            h.title="Choose your class";
            h.body="Choose a training background for your Republic recruit."+
                string(saved?" A new game will replace the checkpoint after the opening conversation.":"");
            h.choices={"Soldier    /    Blaster rifle, extra health and damage",
                       "Scout    /    Pistol, implant and improved healing",
                       "Scoundrel    /    Pistol, improved evasion and critical hits"};break;
        case Mode::Talk:
            h.title=line.speaker.empty()?"Endar Spire":line.speaker;
            h.dialogue=true;h.body=line.text;
            for(const auto& opt:line.choices)h.choices.push_back(opt.text.empty()?"Continue":opt.text);
            if(h.choices.empty())h.choices.push_back("Continue");
            h.controls="D-pad   Select     A   Continue";break;
        case Mode::Pause:
            h.title=battle()?"Tactical pause":"Paused";
            h.body=string(classes[s.role])+"    /    Level "+to_string(s.level)+"    /    "+to_string(s.xp)+
                 " XP    /    "+to_string(s.hp)+" HP\n"+h.objective;
            h.choices={"Resume","Equipment","Journal and controls",battle()?"Queue power attack":"Save here",
                       "Reload checkpoint","Return to Meridian"};break;
        case Mode::Gear:
            h.title="Equipment";
            h.body="Equipped    /    "+itemName(s.weapon)+(have(armor)?"    /    "+itemName(armor):"")+
                 "\nMedpacs "+to_string(h.medpacks)+"     Grenades "+to_string(h.grenades)+
                 "     Repair parts "+to_string(have(parts))+"     Spikes "+to_string(have(spikes));
            weapons.clear();
            for(auto* key:{rifle,pistol,ion,sword,longSword,vibro})if(have(key)){
                weapons.push_back(key);h.choices.push_back(itemName(key)+(s.weapon==key?"   /   Equipped":""));
            }
            h.choices.push_back("Back");break;
        case Mode::Journal:
            h.title="Mission journal";
            h.body=h.objective+"\n\nLT follows the route. RT sprints. A interacts or starts repeated attacks. "
                "LB changes targets. RB throws a grenade. X uses a medpac. B stops attacks. "
                "Y opens the pause menu. Progress saves after each objective.";
            h.choices={"Back"};break;
        case Mode::Level:
            h.title="Level up   /   Choose a benefit";
            h.body="Your defense of the bridge earned a level. Health will be restored.";
            h.choices={"Weapon focus    /    +3 damage","Conditioning    /    +2 defense","Toughness    /    +8 extra health"};break;
        case Mode::Defeat:
            h.title="Defeated";h.body="Retry the encounter from your last checkpoint.";
            h.choices={"Retry","Return to Meridian"};break;
        case Mode::End:
            h.title="Taris   /   Prologue complete";
            h.body="You escaped the Endar Spire and reached the hideout. This build ends at the apartment door.\n\n"+
                 to_string(s.xp)+" XP     /     "+to_string(s.kills)+" enemies defeated";
            h.choices={"Keep exploring the hideout","New game","Return to Meridian"};break;
        case Mode::Playing: {
            Vec3 p=feet(w);
            guidance(p);
            h.waypoint=true;h.distance=remaining(p);
            auto point=(route.size()<2 || h.distance<dist(aim,p)+.42f)?aim:route.front();
            h.bearing=std::remainder(yawTo(p,point)-w.yaw(),tau);
            h.controls="LT   Guide      RT   Sprint      X   Medpac      Y   Pause and gear";
            h.prompt=prompt(nearby(p));
            if(battle()){
                h.enemy=obj(selectedEnemy).name;h.enemyMax=obj(selectedEnemy).hp;
                h.enemyHp=enemyHp.at(selectedEnemy);
                h.recovery=std::clamp(1.f-recovery/1.65f,0.f,1.f);
                h.prompt=attacking?"Auto attack     /     B   Cancel":"A   Attack "+h.enemy;
                h.controls="LT   Approach     LB   Target     RB   Grenade     X   Medpac     Y   Pause";
            }
            break;
        }}
    }
    void tick(RoomWalker& w,float dt,StoryInput in){
        dt=std::isfinite(dt)?std::clamp(dt,0.f,.1f):0.f;
        if(mode==Mode::Playing) {
            for(auto& shot:tracers)shot.time+=dt;
            refresh-=dt;fade-=dt;hitTime-=dt;moving-=dt;
            if(in.menu || (in.back && !battle()))show(Mode::Pause);
            else{
                move(w,dt,in);
                if(in.heal)heal();
                if(battle())fight(w,dt,in);
                else if(in.use)interact(w,nearby(feet(w)));
            }
        }else buttons(w,in);
        draw(w);
        actors(feet(w));
    }
};

std::shared_ptr<StoryGame> StoryGame::prepare(const GameFiles& files,RoomLoad& scene,const fs::path& localState) {
    auto data=loadStoryData(files);
    if(data.objects.empty())return {};
    if(scene.room.name!="m01aa_01a" || scene.areaRooms<17)
        throw std::runtime_error("Incomplete Endar Spire. Recopy the prologue ZIP.");
    auto game=std::make_shared<StoryGame>();
    game->p_=std::make_shared<Impl>();
    auto& p=*game->p_;
    p.root=localState;
    p.saved=!localState.empty() && (decode(localState/"K1.checkpoint",p.checkpoint) ||
                                    decode(localState/"K1.previous",p.checkpoint));
    GameFiles other;
    for(const auto& f:files.files){
        const auto label=lower(f.path.filename().u8string());
        if(label.substr(0,5)=="m02af" || f.path.extension()==".tpc" || f.path.extension()==".tga")
            other.files.push_back(f);
    }
    auto flat=loadRoom(other,1,0);
    if(flat.room.name!="m02af_01a" || !flat.warning.empty())
        throw std::runtime_error("Missing Taris data. Recopy the prologue ZIP.");
    auto& room=scene.room;
    for(auto& t:flat.room.walk){
        t.a.z+=apartmentZ;t.b.z+=apartmentZ;t.c.z+=apartmentZ;
        room.walk.push_back(t);
    }
    for(auto& part:flat.room.parts){
        for(auto& v:part.vertices)v.position.z+=apartmentZ;
        room.parts.push_back(std::move(part));
    }
    room.textures.merge(flat.room.textures);
    p.data=std::move(data);
    for(const auto& b:beats) {
        p.obj(b.id);
        for(const auto& id:b.enemies)p.obj(id);
        if(*b.talk)p.data.line(b.talk,b.entry);
    }
    auto fallen=p.obj("ac3");fallen.model="fallen";fallen.id="jedi_fallen";
    p.data.objects.emplace(fallen.id,fallen);
    for(auto* key:{"trask_run","trask_attack"}) {
        auto alt=p.obj("ac1");alt.id=key;alt.model=key;
        p.data.objects.emplace(alt.id,alt);
    }
    std::vector<ActorPose> poses;
    for(auto& pair:p.data.objects){
        auto& a=pair.second;
        if(a.id[0]=='c')a.pos.z+=apartmentZ;
        p.position[pair.first]=a.pos;
        if(a.model.empty() || a.id=="ac0" || a.id=="ad10" || a.id=="bd2")continue;
        p.ids.push_back(pair.first);
        poses.push_back({a.model,a.pos,a.yaw});
    }
    p.states.resize(p.ids.size()+p.tracers.size());
    appendActors(room,files,poses);
    for(unsigned color:{0x22aaffu,0x25e1ffu,0xff2700u}){
        room.parts.push_back(tracer(static_cast<int>(poses.size()),color));
        poses.emplace_back();
    }
    p.nav.build(room.walk);
    return game;
}
void StoryGame::enter(RoomWalker& w){
    auto& p=*p_;
    p.companion=p.obj("ac1").pos;
    p.draw(w);p.actors(feet(w));
}
void StoryGame::tick(RoomWalker& w,float dt,StoryInput input){p_->tick(w,dt,input);}
const StoryHud& StoryGame::hud() const{return p_->ui;}
const std::vector<ActorState>& StoryGame::actors() const{return p_->states;}
const string& StoryGame::voice() const{return p_->line.voice;}
bool StoryGame::combat() const{return p_->battle() && p_->mode==Impl::Mode::Playing;}
bool StoryGame::taris() const{return p_->s.step>=hideout;}
bool StoryGame::quit() const{return p_->leaving;}
string StoryGame::takeEffect(){string v;v.swap(p_->effect);return v;}
string StoryGame::takeMovie(){string v;v.swap(p_->movie);return v;}
}
