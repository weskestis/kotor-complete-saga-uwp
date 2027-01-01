// SPDX-License-Identifier: GPL-3.0-or-later
#include "combat_view.hpp"
#include "animation.hpp"
#include "campaign.hpp"
#include "materials.hpp"
#include "resources.hpp"
#include "walk.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <deque>
#include <optional>
#include <set>

namespace k1 {
namespace battle {
using namespace materials;
using Size=std::size_t;
using U=std::uint32_t;
constexpr Size absent=~Size(0);
std::string lower(std::string s) {
    for(auto& c:s) if(c>='A' && c<='Z') c=char(c+32);
    if(s=="****") s.clear();
    return s;
}
struct Weapon {
    int wield=0,ammo=0,material=0;
    std::string powerUp,powerDown;
};
struct Equipped {
    int stance=1;
    Weapon main,off;
    bool saber=false;
};
struct Action {
    float hit=.5f;
    std::array<std::string,9> damage,parry,dodge;
};
struct Ammo {
    Emitter bolt,flash;
    std::string shot,impact;
};
struct Effect {
    std::vector<Emitter> parts;
    float height=0;
};
struct CastProfile {
    std::string first,hold,finish,sound;
    float prepare=0,duration=0,catchTime=0;
    bool saber=false,grenade=false;
    Effect hand;
    float seconds() const {return prepare+duration+catchTime;}
};
struct Cast {
    Id target=0;
    int spell=0;
    Position point{};
    double began=0;
    bool heard=false;
};
struct Shield {
    int effect=-1;
    std::map<int,int> appearances;
};
struct Stride {
    float walk=1.813f,run=3.96f;
    int sound=0;
};
struct Gait {
    Position last{};
    float cycle=0;
    bool active=false;
    unsigned steps=0;
};
struct Bank {
    std::map<std::string,Weapon> weapons;
    std::map<std::string,Action> actions;
    std::map<int,Ammo> shots;
    std::map<int,std::vector<Effect>> spells;
    std::map<int,int> programs;
    std::map<int,CastProfile> casts;
    std::map<int,std::string> sounds;
    std::optional<TwoDA> footsteps,impacts;
    std::vector<std::string> surfaces,armors;
    std::vector<Shield> shields;
    std::map<std::string,Texture> textures;
    std::vector<Stride> strides;
    std::filesystem::path root;
    explicit Bank(const Resources& db):root(db.root()) {
        if(!db.has("baseitems",2017) || !db.has("animations",2017)) return;
        if(db.has("appearance",2017)) {
            const auto actors=db.table("appearance");
            strides.resize(actors.rows());
            for(Size i=0;i<strides.size();++i) {
                auto read=[&](const char* key,float& distance) {
                    if(!actors.has(key)) return;
                    const auto& field=actors.get(i,key);
                    float v=0;
                    auto result=std::from_chars(field.data(),field.data()+field.size(),v);
                    if(result.ec==std::errc{} && v>.1f && v<100.f) distance=v;
                };
                read("walkdist",strides[i].walk);
                read("rundist",strides[i].run);
                if(actors.has("footsteptype")) strides[i].sound=actors.integer(i,"footsteptype",0);
            }
        }
        if(db.has("footstepsounds",2017) && db.has("surfacemat",2017)) {
            footsteps=db.table("footstepsounds");
            const auto terrain=db.table("surfacemat");
            for(Size i=0;i<terrain.rows();++i) {
                auto name=lower(terrain.get(i,"name"));
                if(name.empty()) name=terrain.get(i,"sound")=="WT"?"water":"metal";
                if(!footsteps->has(name+"0")) name="stone";
                surfaces.push_back(std::move(name));
            }
        }
        if(db.has("weaponsounds",2017)) impacts=db.table("weaponsounds");
        const auto gear=db.table("baseitems");
        for(Size i=0;i<gear.rows();++i) {
            const auto prefix=lower(gear.get(i,"itemclass"));
            armors.push_back(gear.has("armortype")?lower(gear.get(i,"armortype")):"");
            if(prefix.empty()) continue;
            auto& item=weapons[prefix];
            item.wield=gear.integer(i,"weaponwield",0);
            item.ammo=gear.integer(i,"ammunitiontype",0);
            if(gear.has("weaponmattype")) item.material=gear.integer(i,"weaponmattype",0);
            if(gear.has("powerupsnd")) item.powerUp=lower(gear.get(i,"powerupsnd"));
            if(gear.has("powerdownsnd")) item.powerDown=lower(gear.get(i,"powerdownsnd"));
        }
        if(db.has("combatanimations",2017)) {
            const auto animation=db.table("animations"),combat=db.table("combatanimations");
            auto label=[&](int n) {
                return n>=0 && Size(n)<animation.rows() ? lower(animation.get(n,"name")) : std::string{};
            };
            for(Size i=0;i<combat.rows();++i) {
                int id=-1;
                const auto& key=combat.label(i);
                auto r=std::from_chars(key.data(),key.data()+key.size(),id);
                if(r.ec!=std::errc{} || label(id).empty()) continue;
                auto& action=actions[label(id)];
                action.hit=std::clamp(float(combat.integer(i,"hit1",500))*.001f,.1f,2.5f);
                for(Size j=0;j<9;++j) {
                    const auto suffix=std::to_string(j);
                    action.damage[j]=label(combat.integer(i,"damage"+suffix));
                    action.dodge[j]=label(combat.integer(i,"dodge"+suffix));
                    action.parry[j]=label(combat.integer(i,"parry"+suffix));
                }
            }
        }
        std::set<std::string> refs{"fx_spark","fx_flare01","fx_lightning","fx_beam01","fx_beam02",
            "fx_beam03","fx_drain","fx_fire","fx_laser_01","fx_tex_13","fx_tex_23","fx_tex_stealth",
            "fx_tex_04","fx_tex_07","fx_tex_22","fx_tex_25","fx_flame"};
        if(db.has("spells",2017)) {
            const auto table=db.table("spells");
            std::map<std::string,Effect> hands;
            for(Size i=0;i<table.rows() && i<2048;++i) {
                const auto style=lower(table.get(i,"castanim"));
                if(style.empty()) continue;
                auto& profile=casts[static_cast<int>(i)];
                auto timing=[&](const char* column) {
                    return .001f*std::clamp(table.integer(i,column,0),0,12000);
                };
                profile.prepare=timing("conjtime");profile.duration=timing("casttime");
                profile.catchTime=timing("catchtime");profile.sound=lower(table.get(i,"castsound"));
                if(profile.seconds()<=0) profile.duration=1.5f;
                profile.grenade=style=="throw" && lower(table.get(i,"projtype"))=="grenade";
                profile.saber=style=="throw" && !profile.grenade;
                if(profile.saber) {
                    profile.first="throwsab";profile.hold="throwsablp";profile.finish="catchsab";
                } else if(profile.grenade) profile.first="throwgren";
                else if(profile.sound=="gui_inject") profile.first="inject";
                else if(table.integer(i,"usertype")==4) profile.first="activate";
                else if(style=="monster") profile.first="g1a1";
                else {
                    const char variant=style=="dark"?'3':style=="up"?'2':'1';
                    profile.first="castout";profile.first+=variant;
                    profile.hold="castoutlp";profile.hold+=variant;
                }
                const auto hand=lower(table.get(i,"casthandvisual"));
                if(!hand.empty()) {
                    auto inserted=hands.try_emplace(hand);
                    if(inserted.second) inserted.first->second.parts=load_emitters(db,hand);
                    profile.hand=inserted.first->second;
                    for(const auto& e:profile.hand.parts) refs.insert(e.texture);
                }
            }
        }
        if(db.has("forceshields",2017)) {
            const auto table=db.table("forceshields");
            for(Size i=0;i<table.rows() && i<1024;++i) {
                Shield shield;
                shield.effect=table.integer(i,"visualeffectdef",-1);
                for(int j=1;j<=4;++j) {
                    const auto suffix="_0"+std::to_string(j);
                    const int appearance=table.integer(i,"appearance"+suffix,-1);
                    const int alternate=table.integer(i,"visualeffect"+suffix,-1);
                    if(appearance>=0 && alternate>=0) shield.appearances[appearance]=alternate;
                }
                shields.push_back(std::move(shield));
            }
        }
        if(db.has("ammunitiontypes",2017)) {
            const auto ammo=db.table("ammunitiontypes");
            for(Size i=1;i<ammo.rows() && i<128;++i) {
                Ammo def;
                if(ammo.has("shotsound0")) def.shot=lower(ammo.get(i,"shotsound0"));
                if(ammo.has("impactsound0")) def.impact=lower(ammo.get(i,"impactsound0"));
                for(const auto& e:load_emitters(db,ammo.get(i,"model")))
                    if(def.bolt.texture.empty() || e.texture=="fx_laser_01") def.bolt=e;
                const auto flash=load_emitters(db,ammo.get(i,"muzzleflash"));
                if(!flash.empty()) def.flash=flash.front();
                refs.insert(def.bolt.texture);refs.insert(def.flash.texture);
                shots[static_cast<int>(i)]=std::move(def);
            }
        }
        if(db.has("visualeffects",2017)) {
            const auto vfx=db.table("visualeffects");
            std::map<std::string,std::vector<Emitter>> cache;
            for(Size i=0;i<vfx.rows() && i<1024;++i) {
                // NWScript constants are numeric row *labels* in this
                // table. They are sparse and begin at 1001, not zero.
                int id=-1;
                const auto& title=vfx.label(i);
                auto parsed=std::from_chars(title.data(),title.data()+title.size(),id);
                if(parsed.ec!=std::errc{} || id<0) continue;
                auto program=vfx.integer(i,"progfx_duration",0);
                if(!program) program=vfx.integer(i,"progfx_impact",0);
                programs[id]=program;
                if(vfx.has("soundimpact")) sounds[id]=lower(vfx.get(i,"soundimpact"));
                spells.try_emplace(id);
                for(const auto* key:{"imp_headcon_node","imp_impact_node","imp_root_m_node","imp_root_s_node",
                                     "imp_root_l_node","imp_root_h_node"}) {
                    auto model=lower(vfx.get(i,key));
                    if(model.empty()) continue;
                    auto found=cache.emplace(model,std::vector<Emitter>{});
                    if(found.second) found.first->second=load_emitters(db,model);
                    auto& emitters=found.first->second;
                    if(emitters.empty()) continue;
                    for(const auto& e:emitters) refs.insert(e.texture);
                    const float height=key[4]=='h'?1.68f:key[4]=='i'?1.f:0.f;
                    spells[id].push_back({emitters,height});
                    if(height==0) break; // Choose one body-size variant.
                }
            }
        }
        TextureSource source(db);
        Size remaining=16*1024*1024;
        for(const auto& ref:refs) if(!ref.empty() && source.has(ref)) {
            auto t=source.find(ref);
            if(!t.width || t.cube || t.pixels.size()>remaining) continue;
            remaining-=t.pixels.size();
            textures.emplace(ref,std::move(t));
        }
    }

    Weapon identify(const std::string& name) const {
        auto it=weapons.find(lower(name.substr(0,name.rfind('_'))));
        return it!=weapons.end() ? it->second : Weapon{};
    }
    std::string armor(const Campaign& game,Id target) const {
        if(const auto* victim=game.get(target)) for(const auto id:victim->inventory) {
            const auto* gear=game.get(id);
            if(!gear || gear->equipped!=2) continue;
            const auto index=Size(gear->item.base_item);
            if(index<armors.size() && !armors[index].empty()) return armors[index];
        }
        return "cloth";
    }
    std::string sound(int material,const std::string& name,unsigned choice) const {
        const auto column=name+std::to_string(choice);
        if(!impacts || Size(material)>=impacts->rows() || !impacts->has(column)) return {};
        return lower(impacts->get(Size(material),column));
    }
    Equipped equip(const ModelSpec& spec,const Geometry::Rig& rig) const {
        auto w=identify(spec.rightHand),l=identify(spec.leftHand);
        Equipped out;
        out.saber=w.material==1 || l.material==1;
        out.main=w;out.off=l;
        if(rig.motion && rig.motion->duration("cpause1")>=0) out.stance=0;
        else if(w.wield>=5) out.stance=6;
        else if(w.wield==4) out.stance=l.wield==4?7:5;
        else if(w.wield==3) out.stance=3;
        else if(w.wield==2) out.stance=l.wield>0?4:2;
        else if(w.wield==1) out.stance=8;
        return out;
    }

    bool locomotion(const Entity& actor,int appearance,const Motion& motion,Instance& pose,int wield,Gait& gait) const {
        const auto distance=std::hypot(pose.origin.x-gait.last.x,pose.origin.y-gait.last.y);
        gait.last=pose.origin;
        if(pose.clip!="walk" && pose.clip!="run") {gait.active=false;return false;}
        const bool running=pose.clip=="run" && !actor.stealth;
        auto profile=Size(appearance)<strides.size() ? strides[Size(appearance)] : Stride{};
        const auto stride=running?profile.run:profile.walk;
        const float before=gait.active && distance<=stride ? gait.cycle : 0;
        const float after=gait.active && distance<=stride ? before+distance/stride : 0;
        gait.cycle=std::fmod(after,1.f);
        gait.active=true;
        std::string variant=running?"run":"walk";
        if(actor.stealth) variant="stealth";
        else if(actor.hp>0 && actor.hp<actor.max_hp*.25f) variant+="inj";
        else if(wield==2 || wield==8) variant+="ss";
        else if(wield==3) variant+="st";
        else if(wield==4) variant+="ds";
        else if(wield==6) variant+="rf";
        if(motion.duration(variant)>0) pose.clip=std::move(variant);
        const auto seconds=motion.duration(pose.clip);
        if(seconds>0) pose.clipTime=gait.cycle*seconds;
        if(after==before) return false;
        auto crossed=[&](float phase) {
            return (phase>before && phase<=after) || phase+1.f<=after;
        };
        bool marked=false;
        if(seconds>0) for(const auto& e:motion.events(pose.clip)) if(e.name=="snd_footstep") {
            if(crossed(e.at/seconds)) return true;
            marked=true;
        }
        return !marked && (crossed(.25f) || crossed(.75f));
    }
};
struct Strike {
    Id source=0,target=0;
    int result=0;
    bool ranged=false,off=false;
    double began=0;
    unsigned sequence=0;
    double reported=0;
    std::string attack{},reaction{};
    float release=0,impact=0,length=0;
    Position muzzle{},aim{},returnAim{};
    bool launched=false,swung=false,impacted=false,reflected=false,returned=false;
    bool paired=false,marked=false;
    float previous=-1;
};
struct Visual {
    Id target;
    Position point;
    int effect;
    float duration;
    double began;
    Id source=0;
    bool heard=false;
};
struct Power {
    bool powered=false;
    double since=-10,hold=0;
};
std::string stance(int n,const char* type) {
    return "g"+std::to_string(n)+type;
}
std::string variant(const Motion& motion,int wield,int target,bool ranged,unsigned number) {
    const auto index=std::to_string(wield);
    if(ranged) {
        const auto name="b"+index+"a"+std::to_string(number%3+1);
        if(motion.duration(name)>0) return name;
        return wield==0 ? "b0a1" : "b5a1";
    }
    if(wield>=2 && wield<=4 && target>=2 && target<=4) {
        const auto name="c"+index+"a"+std::to_string(number%5+1);
        if(motion.duration(name)>0) return name;
    }
    if(wield>=2 && wield<=4 && !target) {
        const auto name="m"+index+"a"+std::to_string(number%2+1);
        if(motion.duration(name)>0) return name;
    }
    auto name="g"+index+"a"+std::to_string(number%2+1);
    return motion.duration(name)>0?name:"g1a1";
}

Position locate(const Geometry::Rig& rig,const Instance& pose,const char* label,Position fallback) {
    if(rig.motion) {
        MotionState state;
        std::vector<Bone> skin(rig.motion->count());
        rig.motion->sample(pose,pose.clipTime,state,skin.data());
        rig.motion->anchor(label,state,fallback);
    }
    const float c=std::cos(pose.yaw),s=std::sin(pose.yaw);
    return add(pose.origin,{c*fallback.x+s*fallback.y,c*fallback.y-s*fallback.x,fallback.z});
}
bool landed(int result) {return result==1 || result==2 || result==3;}
void launch(Strike& hit,Size source,Size target,const Geometry& area) {
    auto pose=area.instances[source];
    pose.clip=hit.attack;pose.clipTime=hit.release;pose.loop=false;
    hit.muzzle=locate(area.rigs[source],pose,hit.off?"leftbullethook":"bullethook",
                      {hit.off?-.2f:.2f,.6f,1.25f});
    hit.aim=locate(area.rigs[target],area.instances[target],"impact",{0,0,1.f});
    if(hit.result==9) {
        if(hit.reflected) hit.returnAim=locate(area.rigs[source],pose,"impact",{0,0,1.f});
        else {
            const auto back=sub(hit.muzzle,hit.aim);
            hit.returnAim=add(hit.aim,add(mul(back,.32f),{-back.y*.45f,back.x*.45f,3.f}));
        }
    }
    const auto v=sub(hit.aim,hit.muzzle);
    if(!landed(hit.result) && hit.result!=9) {
        const auto side=unit({-v.y,v.x,0});
        hit.aim=add(hit.aim,mul(side,hit.sequence%2?.7f:-.7f));
        hit.aim.z+=.25f;
    }
    if(hit.ranged) hit.impact=hit.release+std::clamp(std::sqrt(dot(v,v))/35.f,.09f,.55f);
    hit.launched=true;
}

void sparks(std::vector<CombatSprite>& out,Position p,float age,unsigned seed,Position color) {
    if(age<0 || age>=.21f) return;
    const auto weight=1.f-age/.21f;
    out.push_back({"fx_flare01",p,p,color,.38f*weight,weight});
    for(unsigned i=0;i<6;++i) {
        const auto angle=float(i)*2.4f+float(seed%13u);
        Position v{std::cos(angle)*1.7f,std::sin(angle)*1.7f,float(i%4)*.9f};
        auto tip=add(p,mul(v,age));
        tip.z-=4.905f*age*age;
        out.push_back({"fx_spark",sub(tip,mul(v,.045f)),tip,color,.035f,weight,2,2,i%4});
    }
}
void projectile(const Bank& bank,const Equipped& gear,const Strike& hit,float t,std::vector<CombatSprite>& out) {
    if(!hit.ranged) return;
    const auto type=(hit.off ? gear.off : gear.main).ammo;
    auto it=bank.shots.find(type>0 ? type : 1);
    if(it==bank.shots.end()) return;
    const auto& def=it->second;
    const auto age=t-hit.release;
    if(age<0) return;
    if(age<.06f && !def.flash.texture.empty()) {
        out.push_back({def.flash.texture,hit.muzzle,hit.muzzle,def.flash.start.color,
                       std::max(.15f,def.flash.start.size),1-age/.06f});
    }
    const bool returning=t>=hit.impact && hit.result==9;
    const float travel=hit.impact-hit.release;
    if(!def.bolt.texture.empty() && t<hit.impact+(returning?travel:0.f)) {
        const float fraction=(returning?t-hit.impact:age)/travel;
        const auto start=returning?hit.aim:hit.muzzle;
        const auto motion=sub(returning?hit.returnAim:hit.aim,start);
        const auto head=add(start,mul(motion,fraction));
        const auto tail=sub(head,mul(unit(motion),std::min(.7f,fraction*std::sqrt(dot(motion,motion)))));
        out.push_back({def.bolt.texture,tail,head,def.bolt.start.color,
                       std::clamp(def.bolt.start.size,.04f,.25f),1});
    }
}

// Short-lived VFX use the same atlas, colour and size envelopes as their
// model emitters. No script action or damage is applied by the renderer.
void spell(const Effect& fx,Position center,float age,std::vector<CombatSprite>& out) {
    center.z+=fx.height;
    for(const auto& e:fx.parts) {
        const float length=e.life>0 ? e.life : .75f;
        const auto count=static_cast<unsigned>(std::clamp(e.rate,1.f,16.f));
        for(unsigned j=0;j<count && out.size()<128;++j) {
            const float time=age-.025f*float(j);
            if(time<0 || time>=length) continue;
            const float t=time/length;
            const auto& a=t<e.middle ? e.start : e.mid;
            const auto& b=t<e.middle ? e.mid : e.end;
            const auto r=t<e.middle ? t/std::max(.0001f,e.middle) : (t-e.middle)/std::max(.0001f,1-e.middle);
            const float phase=float(j)*2.4f;
            const float spread=std::sin(e.spread*.5f*float((j%4)+1)*.25f);
            const auto radial=add(mul(e.x,std::cos(phase)),mul(e.y,std::sin(phase)));
            const auto direction=unit(add(e.z,mul(radial,spread)));
            auto p=add(center,e.origin);
            p=add(p,mul(radial,.25f*(e.width+e.height)));
            p=add(p,mul(direction,time*(e.velocity+e.randomVelocity*.5f)));
            p.z-=.5f*e.gravity*time*time;
            const auto color=mix(a.color,b.color,r);
            const float size=std::clamp(a.size+(b.size-a.size)*r,.015f,8.f);
            const float alpha=std::clamp(a.alpha+(b.alpha-a.alpha)*r,0.f,1.f);
            const unsigned frame=e.first+static_cast<unsigned>(t*float(std::max(e.first,e.last)-e.first));
            if(alpha>0) out.push_back({e.texture,p,p,color,size,alpha,e.columns,e.rows,frame,e.additive});
        }
    }
}

void skinEffect(Instance& pose,int id,int program,float age,bool sustained) {
    // Programmed effects have no standalone MDL. The energy layer follows
    // the equipped skinned surfaces, including moving arms and headgear.
    if(program==2001 || program==1426 || id==2000) {
        pose.field={"fx_tex_stealth",{.22f,.32f,.56f},.34f,age};
        return;
    }
    Position tint;
    std::string texture="fx_tex_13";
    if((id>=2032 && id<=2035) || id==2063) program=1415;
    if((id>=2056 && id<=2059) || id==2064) program=1413;
    switch(program) {
        case 1413: case 1416: case 1419: case 1420: tint={.18f,.53f,1};break;
        case 1414:tint={.15f,1,.38f};break;
        case 1415: case 1421:tint={1,.21f,.08f};break;
        case 1417: case 1418:tint={.92f,.94f,1};texture="fx_tex_23";break;
        case 1401: case 1410:tint={.54f,.91f,.32f};texture="fx_tex_04";break;
        case 1402: case 1403:tint={1,.34f,.1f};texture="fx_tex_22";break;
        case 1404: case 1405: case 1409: case 1412:tint={.44f,.7f,1};break;
        case 1406: case 1407: case 1411:tint={.6f,.64f,1};texture="fx_tex_07";break;
        case 1422:tint={.6f,.85f,1};texture="fx_tex_23";break;
        case 1424:tint={1,.7f,.44f};texture="fx_tex_25";break;
        case 1201: case 1202:tint={.8f,.45f,1};texture="fx_tex_04";break;
        default:return;
    }
    const float amount=sustained ? .72f+.14f*std::sin(age*5.6f) :
                       std::clamp(1.25f-age*1.75f,0.f,1.f);
    if(amount>0) pose.field={std::move(texture),mul(tint,amount),pose.field.opacity,age};
}

void beam(const Geometry& area,Size source,Size target,int program,float age,std::vector<CombatSprite>& out) {
    if(source==absent || source==target || !area.instances[source].visible || out.size()>=192) return;
    const auto& src=area.rigs[source];
    const auto& dst=area.rigs[target];
    auto a=locate(src,area.instances[source],"rhand",{.2f,.36f,src.height*.68f});
    const auto b=locate(dst,area.instances[target],"impact",{0,0,dst.height*.56f});
    const auto delta=sub(b,a);
    const auto distance=std::sqrt(dot(delta,delta));
    if(distance<.2f || distance>100.f) return;
    const bool lightning=program==608 || program==609 || program==619 || program==621 ||
                         program==1406 || program==1407 || program==1411;
    const bool drain=program==612 || program==613 || program==1402 || program==1403;
    const bool fire=program==614;
    const auto texture=lightning?"fx_lightning":drain?"fx_drain":fire?"fx_laser_01":
                       program==615?"fx_beam03":program==617?"fx_beam02":"fx_beam01";
    const auto tint=lightning ? Position{.63f,.7f,1}:drain || fire ? Position{1,.35f,.1f} :
                    program==615 ? Position{.92f,.4f,1}:Position{.5f,.85f,1};
    const auto color=fire ? tint : Position{1,1,1};
    const auto side=unit({-delta.y,delta.x,0});
    const unsigned pieces=lightning?static_cast<unsigned>(std::clamp(distance*1.25f,4.f,12.f)):1;
    const unsigned strands=lightning?2u:1u;
    const auto tick=std::floor(age*22.f);
    for(unsigned strand=0;strand<strands;++strand) {
        Position from=a;
        for(unsigned j=1;j<=pieces;++j) {
            const auto fraction=float(j)/float(pieces);
            Position to=b;
            if(j!=pieces) {
                const float phase=tick*23.7f+float(j)*11.31f+float(strand)*4.67f;
                const float magnitude=std::min(distance*.055f,.26f)*std::sin(fraction*3.14159265f);
                to=add(mix(a,b,fraction),mul(side,magnitude*std::sin(phase)));
                to.z+=magnitude*std::cos(phase*1.85f);
            }
            const float width=lightning?(strand?.18f:.32f):fire?.3f:.16f;
            out.push_back({texture,from,to,color,width,strand?.62f:1.f,
                           lightning||drain||fire?1u:2u,1,0,true});
            from=to;
        }
    }
    out.push_back({"fx_flare01",a,a,tint,.33f,.88f});
    out.push_back({"fx_flare01",b,b,tint,.46f,.8f});
}

void animateCast(Geometry& area,Size id,Size target,const CastProfile& profile,const Cast& cast,
                 float age,const Equipped& gear) {
    auto& actor=area.instances[id];
    const auto& rig=area.rigs[id];
    if(!actor.visible || !rig.motion || actor.stunt || actor.clip=="die") return;
    Position to=cast.point;
    if(target!=absent) to=area.instances[target].origin;
    const auto direction=sub(to,actor.origin);
    if(target!=id && std::hypot(direction.x,direction.y)>.05f)
        actor.yaw=std::atan2(direction.x,direction.y);
    const float t=age-profile.prepare;
    const auto select=[&](const std::string& name,float elapsed,bool loop) {
        if(name.empty() || rig.motion->duration(name)<0) return;
        actor.clip=name;actor.clipTime=std::max(0.f,elapsed);actor.loop=loop;
    };
    if(!profile.finish.empty() && t>=profile.duration) select(profile.finish,t-profile.duration,false);
    else if(!profile.hold.empty() && t>=0) select(profile.hold,t,true);
    else select(profile.first,age,false);
    if(profile.saber && gear.main.material==1 && t>=0 && t<profile.duration) {
        const float c=std::cos(actor.yaw),s=std::sin(actor.yaw);
        const float height=target==absent ? .95f : area.rigs[target].height*.55f;
        actor.thrown={{c*direction.x-s*direction.y,s*direction.x+c*direction.y,
                       direction.z+height},t/profile.duration};
    }
    if(!profile.hand.parts.empty() && t>=0 && t<profile.duration) {
        auto hand=locate(rig,actor,"rhand",{.25f,.3f,1.2f});
        spell(profile.hand,hand,std::fmod(t,.65f),actor.bursts);
    }
    if(profile.grenade && age>.56f && age<profile.seconds()) {
        auto release=actor;
        release.clipTime=.56f;
        auto hand=locate(rig,release,"rhand",{.25f,.3f,1.2f});
        const float travel=(age-.56f)/(profile.seconds()-.56f);
        auto point=mix(hand,to,travel);
        point.z+=6.f*travel*(1.f-travel);
        actor.bursts.push_back({"fx_flare01",point,point,{1,.55f,.12f},.17f,.8f});
    }
}
} // namespace battle

struct CombatView::State {
    std::shared_ptr<const battle::Bank> bank;
    std::weak_ptr<SceneCache> area;
    std::vector<Id> actors;
    std::vector<battle::Equipped> equipment;
    std::vector<battle::Power> power;
    std::vector<battle::Gait> gait;
    std::deque<battle::Strike> hits;
    std::deque<battle::Visual> effects;
    std::map<Id,battle::Cast> casts;
    std::vector<Effects::ActiveVisual> applied;
    std::map<Id,double> starts;
    std::map<Id,unsigned> counters;
    std::map<Id,double> deaths;
};

void CombatView::prepare(const Resources& db,Geometry& area,const std::vector<ModelSpec>& specs,
                         const std::vector<Id>& actors) {
    auto next=std::make_shared<State>();
    next->bank=state_ && state_->bank->root==db.root() ? state_->bank : std::make_shared<battle::Bank>(db);
    for(const auto& image:next->bank->textures) area.textures.try_emplace(image.first,image.second);
    const auto count=std::min(specs.size(),area.rigs.size());
    for(std::size_t i=0;i<count;++i) next->equipment.push_back(next->bank->equip(specs[i],area.rigs[i]));
    next->power.resize(count);
    next->gait.resize(count);
    next->area=area.cache;
    next->actors=actors;
    if(state_ && area.cache && state_->area.lock()==area.cache && actors.size()==count) {
        next->hits=std::move(state_->hits);
        next->effects=std::move(state_->effects);
        next->casts=std::move(state_->casts);
        next->starts=std::move(state_->starts);
        next->counters=std::move(state_->counters);
        next->deaths=std::move(state_->deaths);
        std::map<Id,std::size_t> previous;
        for(std::size_t i=0;i<state_->actors.size() && i<state_->power.size();++i)
            previous[state_->actors[i]]=i;
        for(std::size_t i=0;i<count;++i) if(auto it=previous.find(actors[i]);it!=previous.end()) {
            next->power[i]=state_->power[it->second];
            next->gait[i]=state_->gait[it->second];
        }
    } else if(state_) {
        for(auto it=blades_.begin();it!=blades_.end();) {
            if(!it->second.pending) it=blades_.erase(it);
            else ++it;
        }
    }
    state_=std::move(next);
}
void CombatView::strike(std::uint32_t a,std::uint32_t b,int result,bool ranged,bool off,double now) {
    if(!state_ || !a || !b) return;
    // A reflected bolt reports two results in succession: the block and
    // the damage returned to its shooter. Keep the original ammunition,
    // trajectory and muzzle. The defender never fires a second weapon.
    if(!state_->hits.empty() && ranged && result==1 && !off) {
        auto& prior=state_->hits.back();
        if(prior.ranged && prior.result==9 && !prior.reflected && prior.reported==now &&
           prior.source==b && prior.target==a) {
            prior.reflected=true;
            return;
        }
    }
    if(state_->hits.size()>=128) state_->hits.pop_front();
    // A dual-wield or extra-attack round can deliver multiple combat
    // results at one simulation instant. Stagger the visible impacts.
    float delay=0;
    float duel=0;
    for(const auto& queued:state_->hits) {
        if(queued.source==a && queued.began>=now-.0001) delay+=ranged?.18f:.28f;
        if(!queued.ranged && !ranged && queued.source==b && queued.target==a)
            duel=std::max(duel,float(queued.began-now)+1.47f);
    }
    // Two combatants can roll attacks in the same tick. Leave the first
    // attacker and defender together until their paired animations finish.
    const auto began=now+std::min(std::max(duel,delay),1.52f);
    state_->hits.push_back({a,b,result,ranged,off,began,state_->counters[a]++,now});
    if(!ranged || result==9) for(auto id:{a,b}) {
        auto actor=std::find(state_->actors.begin(),state_->actors.end(),id);
        if(actor==state_->actors.end()) continue;
        const auto i=std::size_t(actor-state_->actors.begin());
        if(i<state_->power.size()) state_->power[i].hold=std::max(state_->power[i].hold,began+1.68);
    }
}
void CombatView::visual(std::uint32_t actor,int effect,float seconds,double now,std::uint32_t source) {
    if(!state_ || !state_->bank->spells.count(effect)) return;
    if(state_->effects.size()>=128) state_->effects.pop_front();
    state_->effects.push_back({actor,{},effect,seconds,now,source});
}
void CombatView::visual_at(Position point,int effect,float seconds,double now) {
    if(!state_ || !state_->bank->spells.count(effect)) return;
    visual(0,effect,seconds,now);
    state_->effects.back().point=point;
}
void CombatView::cast(std::uint32_t actor,std::uint32_t target,int spell,Position destination,double now) {
    if(!state_ || !actor || !state_->bank->casts.count(spell)) return;
    state_->casts[actor]={target,spell,destination,now};
}
void CombatView::lightsaber(std::uint32_t actor,bool overrideActive,bool powered,bool transition) {
    // Module entry scripts can run before the character meshes have loaded.
    if(actor) blades_[actor]={overrideActive,powered,transition,true};
}

std::string CombatView::footstep(int appearance,int surface,unsigned step) const {
    using battle::Size;
    if(!state_) return {};
    const auto& bank=*state_->bank;
    if(!bank.footsteps || Size(surface)>=bank.surfaces.size()) return {};
    const auto row=Size(appearance)<bank.strides.size()?Size(bank.strides[Size(appearance)].sound):0;
    const auto& table=*bank.footsteps;
    if(row>=table.rows()) return {};
    const auto column=bank.surfaces[Size(surface)]+std::to_string(step%3);
    std::string ref;
    if(table.has(column)) ref=battle::lower(table.get(row,column));
    if(ref.empty() && table.has("rolling")) ref=battle::lower(table.get(row,"rolling"));
    return ref;
}

void CombatView::pose(Campaign& game,Geometry& area,const std::vector<Id>& actors,
                      const std::vector<ModelSpec>& specs,const WalkMesh* floor) {
    using namespace battle;
    if(!state_ || actors.empty() || actors.size()!=specs.size() ||
       actors.size()!=area.instances.size() || actors.size()!=state_->equipment.size()) return;
    auto& s=*state_;
    const auto& bank=*s.bank;
    const auto now=game.now;
    auto slot=[&](Id id) {
        auto it=std::find(actors.begin(),actors.end(),id);
        return it==actors.end()?absent:Size(it-actors.begin());
    };
    const auto* listener=game.get(game.leader);
    const auto cue=[&](const std::string& ref,Position at) {
        if(ref.empty() || game.sound_queue.size()>=32) return;
        if(listener && std::hypot(listener->pose.x-at.x,listener->pose.y-at.y)>24.f) return;
        game.sound_queue.push_back(ref);
    };
    const auto effectCue=[&](int effect,Position at) {
        const auto sound=bank.sounds.find(effect);
        if(sound!=bank.sounds.end()) cue(sound->second,at);
    };
    for(Size i=0;i<actors.size();++i) {
        auto& p=area.instances[i];
        p.bursts.clear();
        p.field={};
        p.thrown={};
        const auto& equip=s.equipment[i];
        if(!p.visible || !area.rigs[i].motion) continue;
        auto found=game.entities.find(actors[i]);
        if(found==game.entities.end() || found->second.kind!=ObjectKind::Creature) continue;
        const auto& entity=found->second;
        const auto disguise=game.magic.disguise(entity.id);
        const int appearance=disguise>=0?disguise:entity.appearance;
        if(bank.locomotion(entity,appearance,*area.rigs[i].motion,p,equip.stance,s.gait[i]) && floor &&
           listener && std::hypot(listener->pose.x-p.origin.x,listener->pose.y-p.origin.y)<7.f) {
            const auto material=floor->surface(p.origin);
            cue(footstep(appearance,material,s.gait[i].steps++),p.origin);
        }
        if(entity.stealth && !entity.dying) {
            skinEffect(p,2000,2001,float(std::fmod(now,120.)),true);
            if(p.clip=="pause1" && area.rigs[i].motion->duration("pausestl")>0) {
                p.clip="pausestl";p.clipTime=-1;
            }
        }
        auto& power=s.power[i];
        if(entity.target || (entity.animation==-3 && entity.anim_time>0)) power.hold=now+1.2;
        if(auto cast=s.casts.find(actors[i]);cast!=s.casts.end()) {
            const auto& profile=bank.casts.at(cast->second.spell);
            if(profile.saber) power.hold=std::max(power.hold,cast->second.began+profile.seconds()+1.2);
        }
        const bool active=!entity.dying && now<power.hold;
        if(active && p.clip=="pause1") {
            const auto ready=equip.stance ? stance(equip.stance,"r1") : "creadyr";
            if(area.rigs[i].motion->duration(ready)>0) {p.clip=ready;p.clipTime=-1;}
        }
        const bool scripted=entity.animation>=0 && (entity.animation_loop || entity.anim_time>0);
        if(!entity.dying && !scripted && (p.clip=="pause1" || p.clip=="tlknorm")) {
            const auto& rig=*area.rigs[i].motion;
            if(entity.hp>0 && entity.hp<entity.max_hp*.25f) {
                const char* hurt=p.clip=="pause1"?"pauseinj":"talkinj";
                if(rig.duration(hurt)>0) p.clip=hurt;
            }
            // Avoid synchronized breathing and eye blinks when several
            // characters use one supermodel. Keep the same phase across
            // an equipment refresh without consuming gameplay randomness.
            const auto period=rig.duration(p.clip);
            if(period>0 && (p.clip=="pause1" || p.clip=="pauseinj")) {
                const auto phase=double((entity.id*2654435761u)>>8)/16777216.;
                p.clipTime=static_cast<float>(std::fmod(now+period*phase,period));
            }
        }
        if(equip.saber) {
            bool powered=active,transition=true;
            if(auto it=blades_.find(actors[i]);it!=blades_.end()) {
                auto& command=it->second;
                transition=command.pending && command.transition;
                command.pending=false;
                if(command.enabled) powered=command.powered;
                else blades_.erase(it);
            }
            if(power.powered!=powered) {
                power.powered=powered;
                power.since=transition ? now : now-10;
                const auto& saber=equip.main.material==1?equip.main:equip.off;
                if(transition) cue(powered?saber.powerUp:saber.powerDown,p.origin);
            }
            p.weaponTime=std::max(0.f,float(now-power.since));
            p.weaponClip=powered ? (p.weaponTime<.8f?"powerup":"powered") :
                                  (p.weaponTime<.4f?"powerdown":"off");
        }
        if(entity.dying) {
            auto& when=s.deaths.try_emplace(entity.id,now).first->second;
            p.clip="die";p.loop=false;p.clipTime=std::max(0.f,float(now-when));
        } else s.deaths.erase(entity.id);
    }
    for(auto it=s.hits.begin();it!=s.hits.end();) {
        auto& hit=*it;
        const auto src=slot(hit.source),dst=slot(hit.target);
        const auto t=static_cast<float>(now-hit.began);
        if(src==absent || dst==absent || t>3.5f || !area.rigs[src].motion) {
            it=s.hits.erase(it);continue;
        }
        ++it;
        auto& actor=area.instances[src];
        auto& victim=area.instances[dst];
        auto& attack=*area.rigs[src].motion;
        if(hit.attack.empty()) {
            const auto other=s.equipment[dst].stance;
            hit.attack=variant(attack,s.equipment[src].stance,other,hit.ranged,hit.sequence);
            hit.length=std::clamp(attack.duration(hit.attack),.55f,2.7f);
            hit.release=hit.ranged ? .28f : .5f;
            if(auto action=bank.actions.find(hit.attack);action!=bank.actions.end()) {
                const auto& a=action->second;
                if(!hit.ranged) hit.release=a.hit;
                hit.reaction=(landed(hit.result)?a.damage:hit.result==9?a.parry:a.dodge)[Size(other)];
            }
            if(!hit.ranged) {
                for(const auto& event:attack.events(hit.attack)) {
                    if(event.name=="hit") hit.release=event.at;
                    if(event.name.compare(0,5,"swing")==0) hit.marked=true;
                }
                if(const auto& motion=area.rigs[dst].motion)
                    for(const auto& event:motion->events(hit.reaction))
                        if(event.name=="contact") {hit.paired=true;break;}
            }
            hit.impact=hit.release;
            if(auto death=s.deaths.find(hit.target);death!=s.deaths.end())
                death->second=hit.began+hit.release+(hit.ranged?.15:0.);
        }
        if(t<0) continue;
        if(t<hit.length && actor.clip!="die") {
            actor.clip=hit.attack;actor.clipTime=t;actor.loop=false;
        }
        const auto& equip=s.equipment[src];
        const auto& weapon=hit.off?equip.off:equip.main;
        const auto shot=bank.shots.find(weapon.ammo>0?weapon.ammo:1);
        const auto previous=hit.previous;
        hit.previous=t;
        if(hit.marked) {
            unsigned index=hit.sequence;
            for(const auto& event:attack.events(hit.attack)) {
                if(event.name.compare(0,5,"swing")!=0)continue;
                if(event.at>previous && event.at<=t)
                    cue(bank.sound(weapon.material,event.name,index%3),actor.origin);
                ++index;
            }
        }
        if(hit.paired && area.rigs[dst].motion) {
            const auto& defend=*area.rigs[dst].motion;
            if(t<defend.duration(hit.reaction) && (victim.clip!="die" || t<hit.release)) {
                victim.clip=hit.reaction;victim.clipTime=t;victim.loop=false;
                const auto delta=sub(actor.origin,victim.origin);
                if(!victim.stunt && std::hypot(delta.x,delta.y)>.1f)
                    victim.yaw=std::atan2(delta.x,delta.y);
            }
            for(const auto& event:defend.events(hit.reaction)) {
                if(event.name!="contact" || event.at>t) continue;
                if(landed(hit.result) && std::abs(event.at-hit.release)<.075f)continue;
                const auto contact=add(mix(actor.origin,victim.origin,.5f),{0,0,1.15f});
                if(event.at>previous)cue(bank.sound(weapon.material,"clash",hit.sequence%2),contact);
                sparks(actor.bursts,contact,t-event.at,hit.sequence,{1,.8f,.42f});
            }
        }
        if(!hit.marked && !hit.swung && t>=hit.release-(hit.ranged?0.f:.2f)) {
            hit.swung=true;
            if(hit.ranged) {
                if(shot!=bank.shots.end()) cue(shot->second.shot,actor.origin);
            } else {
                const auto swing=hit.sequence%4==3?"swingtwirl":hit.sequence%2?"swinglong":"swingshort";
                cue(bank.sound(weapon.material,swing,hit.sequence%3),actor.origin);
            }
        }
        if(t>=hit.release && !hit.launched) {
            launch(hit,src,dst,area);
            if(hit.reflected) {
                auto death=s.deaths.find(hit.source);
                if(death!=s.deaths.end()) death->second=hit.began+hit.impact*2-hit.release;
            }
        }
        if(!hit.launched) continue;
        projectile(bank,s.equipment[src],hit,t,actor.bursts);
        const auto age=t-hit.impact;
        if(age<0) continue;
        if(!hit.impacted) {
            hit.impacted=true;
            if(hit.result==9) {
                cue(bank.sound(s.equipment[dst].main.material,"parry",hit.sequence%2),hit.aim);
            } else if(hit.ranged) {
                if(landed(hit.result) && shot!=bank.shots.end()) cue(shot->second.impact,hit.aim);
            } else if(landed(hit.result)) {
                cue(bank.sound(weapon.material,bank.armor(game,hit.target),hit.sequence%2),hit.aim);
            } else if(!hit.paired && hit.reaction.size()>2 && hit.reaction[2]=='p') {
                cue(bank.sound(weapon.material,"clash",hit.sequence%2),hit.aim);
            }
        }
        if(landed(hit.result) || hit.result==9)
            sparks(actor.bursts,hit.aim,age,hit.sequence,{1,.77f,.36f});
        if(hit.reflected) {
            const float returned=age-(hit.impact-hit.release);
            if(returned>=0) {
                if(!hit.returned && shot!=bank.shots.end()) cue(shot->second.impact,hit.returnAim);
                hit.returned=true;
                sparks(actor.bursts,hit.returnAim,returned,hit.sequence+1,{1,.65f,.25f});
                if(actor.clip!="die" && returned<.65f) {
                    const auto stagger=stance(equip.stance,"d1");
                    if(attack.duration(stagger)>returned) {
                        actor.clip=stagger;actor.clipTime=returned;actor.loop=false;
                    }
                }
            }
        }
        if(hit.paired || victim.clip=="die" || !area.rigs[dst].motion || age>.65f) continue;
        auto& defend=*area.rigs[dst].motion;
        if(hit.reaction.empty() || defend.duration(hit.reaction)<0)
            hit.reaction=landed(hit.result)?"g1d1":"g1g1";
        if(defend.duration(hit.reaction)>age) {
            victim.clip=hit.reaction;victim.clipTime=age;victim.loop=false;
        }
    }
    for(auto it=s.casts.begin();it!=s.casts.end();) {
        auto& cast=it->second;
        const auto& profile=bank.casts.at(cast.spell);
        const auto id=slot(it->first);
        const float age=float(now-cast.began);
        if(id==absent || age>=profile.seconds()) {it=s.casts.erase(it);continue;}
        ++it;
        if(age<0) continue;
        if(!cast.heard) {cue(profile.sound,area.instances[id].origin);cast.heard=true;}
        animateCast(area,id,slot(cast.target),profile,cast,age,s.equipment[id]);
    }
    const auto renderVisual=[&](Size who,Id source,int effect,Position point,float age,bool sustained,bool onActor) {
        const auto def=bank.spells.find(effect);
        if(def==bank.spells.end()) return;
        auto& out=area.instances[who];
        if(onActor && !out.visible) return;
        for(const auto& entry:def->second) spell(entry,point,sustained?std::fmod(age,1.5f):age,out.bursts);
        if(!onActor) return;
        const auto program=bank.programs.at(effect);
        skinEffect(out,effect,program,age,sustained);
        if((sustained || age<.65f) && ((program>=608 && program<=621) || program==1402 ||
             program==1403 || program==1406 || program==1407 || program==1411))
            beam(area,slot(source),who,program,age,out.bursts);
    };
    game.magic.active_visuals(s.applied);
    std::map<Id,double> running;
    for(const auto& fx:s.applied) {
        const auto who=slot(fx.target);
        if(who==absent) continue;
        int effect=fx.effect;
        if(fx.shield>=0 && Size(fx.shield)<bank.shields.size()) {
            const auto& shield=bank.shields[Size(fx.shield)];
            effect=shield.effect;
            if(const auto* entity=game.get(fx.target)) {
                const auto found=shield.appearances.find(entity->appearance);
                if(found!=shield.appearances.end()) effect=found->second;
            }
        }
        const auto onset=s.starts.try_emplace(fx.key,now);
        if(onset.second) effectCue(effect,area.instances[who].origin);
        const auto started=onset.first->second;
        running.emplace(fx.key,started);
        const float age=std::max(0.f,static_cast<float>(now-started));
        if(fx.posture) {
            auto& actor=area.instances[who];
            const auto& rig=area.rigs[who];
            if(rig.motion && actor.visible && actor.clip!="die" && rig.motion->duration(fx.posture)>=0) {
                actor.clip=fx.posture;actor.clipTime=age;actor.loop=actor.clip!="prone";actor.thrown={};
            }
            continue;
        }
        renderVisual(who,fx.source,effect,area.instances[who].origin,age,true,true);
    }
    s.starts.swap(running);
    for(auto it=s.effects.begin();it!=s.effects.end();) {
        auto& fx=*it;
        const auto who=fx.target?slot(fx.target):0;
        const auto age=float(now-fx.began);
        if(who==absent || (fx.duration>=0 && age>(fx.duration>0?fx.duration:3.f))) {
            it=s.effects.erase(it);continue;
        }
        ++it;
        auto& out=area.instances[who];
        const auto point=fx.target?out.origin:fx.point;
        if(age>=0) {
            if(!fx.heard) {effectCue(fx.effect,point);fx.heard=true;}
            renderVisual(who,fx.source,fx.effect,point,age,fx.duration!=0,fx.target!=0);
        }
    }
}
} // namespace k1
