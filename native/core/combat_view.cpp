// SPDX-License-Identifier: GPL-3.0-or-later
#include "combat_view.hpp"
#include "animation.hpp"
#include "campaign.hpp"
#include "materials.hpp"
#include "resources.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <deque>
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
struct Weapon { int wield=0,ammo=0;bool blade=false; };
struct Equipped { int stance=1,main=0,off=0;bool saber=false; };
struct Action {
    float hit=.5f;
    std::array<std::string,9> damage,parry,dodge;
};
struct Ammo {
    Emitter bolt,flash;
};
struct Effect {
    std::vector<Emitter> parts;
    float height=0;
};
struct Stride {
    float walk=1.813f,run=3.96f;
};
struct Gait {
    Position last{};
    float cycle=0;
    bool active=false;
};
struct Bank {
    std::map<std::string,Weapon> weapons;
    std::map<std::string,Action> actions;
    std::map<int,Ammo> shots;
    std::map<int,std::vector<Effect>> spells;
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
            }
        }
        const auto gear=db.table("baseitems");
        for(Size i=0;i<gear.rows();++i) {
            const auto prefix=lower(gear.get(i,"itemclass"));
            if(!prefix.empty()) weapons[prefix]={gear.integer(i,"weaponwield",0),gear.integer(i,"ammunitiontype",0),
                                                   prefix.find("sbr")!=std::string::npos};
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
        std::set<std::string> refs{"fx_spark","fx_flare01"};
        if(db.has("ammunitiontypes",2017)) {
            const auto ammo=db.table("ammunitiontypes");
            for(Size i=1;i<ammo.rows() && i<128;++i) {
                Ammo def;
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
                    spells[static_cast<int>(i)].push_back({emitters,height});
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
    Equipped equip(const ModelSpec& spec,const Geometry::Rig& rig) const {
        auto w=identify(spec.rightHand),l=identify(spec.leftHand);
        Equipped out;
        out.saber=w.blade||l.blade;
        out.main=w.ammo;out.off=l.ammo;
        if(rig.motion && rig.motion->duration("cpause1")>=0) out.stance=0;
        else if(w.wield>=5) out.stance=6;
        else if(w.wield==4) out.stance=l.wield==4?7:5;
        else if(w.wield==3) out.stance=3;
        else if(w.wield==2) out.stance=l.wield>0?4:2;
        else if(w.wield==1) out.stance=8;
        return out;
    }

    void locomotion(const Entity& actor,const Motion& motion,Instance& pose,int wield,Gait& gait) const {
        const auto distance=std::hypot(pose.origin.x-gait.last.x,pose.origin.y-gait.last.y);
        gait.last=pose.origin;
        if(pose.clip!="walk" && pose.clip!="run") {gait.active=false;return;}
        const bool running=pose.clip=="run" && !actor.stealth;
        auto profile=actor.appearance>=0 && Size(actor.appearance)<strides.size() ?
            strides[Size(actor.appearance)] : Stride{};
        const auto stride=running?profile.run:profile.walk;
        if(!gait.active || distance>stride) gait.cycle=0;
        else gait.cycle=std::fmod(gait.cycle+distance/stride,1.f);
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
    }
};
struct Strike {
    Id source=0,target=0;
    int result=0;
    bool ranged=false,off=false;
    double began=0;
    unsigned sequence=0;
    std::string attack{},reaction{};
    float release=0,impact=0,length=0;
    Position muzzle{},aim{};
    bool launched=false;
};
struct Visual {
    Id target;
    Position point;
    int effect;
    float duration;
    double began;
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
    const auto type=hit.off ? gear.off : gear.main;
    auto it=bank.shots.find(type>0 ? type : 1);
    if(it==bank.shots.end()) return;
    const auto& def=it->second;
    const auto age=t-hit.release;
    if(age<0) return;
    if(age<.06f && !def.flash.texture.empty()) {
        out.push_back({def.flash.texture,hit.muzzle,hit.muzzle,def.flash.start.color,
                       std::max(.15f,def.flash.start.size),1-age/.06f});
    }
    if(!def.bolt.texture.empty() && t<hit.impact) {
        const float fraction=age/(hit.impact-hit.release);
        const auto motion=sub(hit.aim,hit.muzzle);
        const auto head=add(hit.muzzle,mul(motion,fraction));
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
    if(state_->hits.size()>=128) state_->hits.pop_front();
    // A dual-wield or extra-attack round can deliver multiple combat
    // results at one simulation instant. Stagger the visible impacts.
    float delay=0;
    for(const auto& queued:state_->hits)
        if(queued.source==a && queued.began>=now-.0001) delay+=ranged?.18f:.28f;
    state_->hits.push_back({a,b,result,ranged,off,now+std::min(delay,1.25f),state_->counters[a]++});
}
void CombatView::visual(std::uint32_t actor,int effect,float seconds,double now) {
    if(!state_ || !state_->bank->spells.count(effect)) return;
    if(state_->effects.size()>=128) state_->effects.pop_front();
    state_->effects.push_back({actor,{},effect,seconds,now});
}
void CombatView::visual_at(Position point,int effect,float seconds,double now) {
    if(!state_ || !state_->bank->spells.count(effect)) return;
    visual(0,effect,seconds,now);
    state_->effects.back().point=point;
}
void CombatView::lightsaber(std::uint32_t actor,bool overrideActive,bool powered,bool transition) {
    // Module entry scripts can run before the character meshes have loaded.
    if(actor) blades_[actor]={overrideActive,powered,transition,true};
}

void CombatView::pose(const Campaign& game,Geometry& area,const std::vector<Id>& actors,
                      const std::vector<ModelSpec>& specs) {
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
    for(Size i=0;i<actors.size();++i) {
        auto& p=area.instances[i];
        p.bursts.clear();
        const auto& equip=s.equipment[i];
        if(!p.visible || !area.rigs[i].motion) continue;
        auto found=game.entities.find(actors[i]);
        if(found==game.entities.end() || found->second.kind!=ObjectKind::Creature) continue;
        const auto& entity=found->second;
        bank.locomotion(entity,*area.rigs[i].motion,p,equip.stance,s.gait[i]);
        auto& power=s.power[i];
        if(entity.target || (entity.animation==-3 && entity.anim_time>0)) power.hold=now+1.2;
        const bool active=!entity.dying && now<power.hold;
        if(active && p.clip=="pause1") {
            const auto ready=equip.stance ? stance(equip.stance,"r1") : "creadyr";
            if(area.rigs[i].motion->duration(ready)>0) {p.clip=ready;p.clipTime=-1;}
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
            hit.impact=hit.release;
            if(auto death=s.deaths.find(hit.target);death!=s.deaths.end())
                death->second=hit.began+hit.release+(hit.ranged?.15:0.);
        }
        if(t<0) continue;
        if(t<hit.length && actor.clip!="die") {
            actor.clip=hit.attack;actor.clipTime=t;actor.loop=false;
        }
        if(t>=hit.release && !hit.launched) launch(hit,src,dst,area);
        if(!hit.launched) continue;
        projectile(bank,s.equipment[src],hit,t,actor.bursts);
        const auto age=t-hit.impact;
        if(age<0) continue;
        if(landed(hit.result) || hit.result==9)
            sparks(actor.bursts,hit.aim,age,hit.sequence,{1,.77f,.36f});
        if(victim.clip=="die" || !area.rigs[dst].motion || age>.65f) continue;
        auto& defend=*area.rigs[dst].motion;
        if(hit.reaction.empty() || defend.duration(hit.reaction)<0)
            hit.reaction=landed(hit.result)?"g1d1":"g1g1";
        if(defend.duration(hit.reaction)>age) {
            victim.clip=hit.reaction;victim.clipTime=age;victim.loop=false;
        }
    }
    for(auto it=s.effects.begin();it!=s.effects.end();) {
        const auto& fx=*it;
        const auto who=fx.target?slot(fx.target):0;
        const auto age=float(now-fx.began);
        if(who==absent || (fx.duration>=0 && age>(fx.duration>0?fx.duration:3.f))) {
            it=s.effects.erase(it);continue;
        }
        ++it;
        auto& out=area.instances[who];
        const auto point=fx.target?out.origin:fx.point;
        for(const auto& entry:bank.spells.at(fx.effect))
            spell(entry,point,fx.duration==0?age:std::fmod(age,1.5f),out.bursts);
    }
}
} // namespace k1
