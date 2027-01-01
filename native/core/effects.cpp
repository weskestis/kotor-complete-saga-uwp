// SPDX-License-Identifier: GPL-3.0-or-later
// KOTOR I effect values are opaque script handles. Templates are immutable.
// Each application gets its own linked group, timers and expendable pools.
#include "effects.hpp"
#include "campaign.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <limits>
#include <set>
#include <stdexcept>
#include <tuple>

namespace k1 {
namespace {
using V=ncs::Value;
using K=ncs::Kind;
using Text=std::string_view;

struct Power {
    Id caster=0, target=0, location=0, item=0;
    int id=-1, meta=0, dc=0, harmful=0, feat=-1;
};
struct Part {
    std::string name;
    std::vector<V> args;
    int type=0, subtype=8, spell=-1, feat=-1, icon=-1;
    int race=-1, alignment=-1;
    Id creator=0;
    bool trap=false;
    int number(std::size_t i=0) const {
        return i<args.size()?std::clamp(args[i].i,-1000000,1000000):0;
    }
};
struct Instance {
    Part part;
    Id target=0, group=0;
    int duration=0;
    double remaining=0, interval=0, phase=0;
    int limit=0, pool=0, mask=0, vulnerable=0, hp=0, force=0;
    std::array<int,6> penalty{};
};
struct Talent {
    int type=-1, id=-1, category=0, cr=0;
};
// PC 1.03 005a5d70. The four hex digits are independent selectors.
// Only F is a wildcard. For instance 0x1408 (medpacs) must never match
// 0x1104 (melee feats), even though both start with 1.
bool matches_category(int category,int query) {
    for(int mask=0xf;mask<=0xf000;mask<<=4)
        if((query&mask)!=mask && ((query^category)&mask)!=0)return false;
    return true;
}

int base_type(Text n) {
    // Public EFFECT_TYPE numbers differ from NCS engine-command IDs.
    static const std::map<Text,int> types{
        {"EffectDamageResistance",1},{"EffectRegenerate",3},{"EffectDamageReduction",7},
        {"EffectTemporaryHitpoints",9},{"EffectEntangle",11},{"EffectResurrection",14},
        {"EffectImmunity",15},{"EffectAreaOfEffect",20},{"EffectBeam",21},
        {"EffectConfused",24},{"EffectFrightened",25},{"EffectParalyze",27},
        {"EffectStunned",29},{"EffectSleep",30},{"EffectPoison",31},{"EffectHaste",36},
        {"EffectAbilityIncrease",38},{"EffectAbilityDecrease",39},
        {"EffectAttackIncrease",40},{"EffectAttackDecrease",41},
        {"EffectDamageIncrease",42},{"EffectDamageDecrease",43},
        {"EffectDamageImmunityIncrease",44},{"EffectDamageImmunityDecrease",45},
        {"EffectACIncrease",46},{"EffectACDecrease",47},
        {"EffectMovementSpeedIncrease",48},{"EffectMovementSpeedDecrease",49},
        {"EffectSavingThrowIncrease",50},{"EffectSavingThrowDecrease",51},
        {"EffectForceResistanceIncrease",52},{"EffectForceResistanceDecrease",53},
        {"EffectSkillIncrease",54},{"EffectSkillDecrease",55},{"EffectInvisibility",56},
        {"EffectDispelMagicAll",59},{"EffectDamageShield",60},{"EffectDisguise",62},
        {"EffectTrueSeeing",64},{"EffectSeeInvisible",65},{"EffectTimeStop",66},
        {"EffectSpellLevelAbsorption",68},{"EffectDispelMagicBest",69},{"EffectMissChance",71},
        {"EffectConcealment",72},{"EffectSpellImmunity",73},{"EffectAssuredHit",74},
        {"EffectVisualEffect",75},{"EffectLightsaberThrow",76},{"EffectForceJump",77},
        {"EffectAssuredDeflection",78},{"EffectHorrified",25},{"EffectDroidStun",29},
        {"EffectCutSceneHorrified",25},{"EffectCutSceneParalyze",27},{"EffectCutSceneStunned",29},
        {"EffectChoke",27},{"EffectWhirlWind",27},{"EffectKnockdown",29},{"EffectForcePushed",29}
    };
    auto i=types.find(n);
    return i==types.end()?0:i->second;
}
int immunity(const Part& p) {
    if(p.name=="EffectKnockdown" || p.name=="EffectForcePushed") return 28;
    if(p.name=="EffectDeath") return 32;
    if(p.name.find("EffectCutScene")==0) return 0;
    switch(p.type) {
        case 11:return 10;
        case 24:return 16;
        case 25:return 4;
        case 27:return 6;
        case 29:return 12;
        case 30:return 13;
        case 31:return 2;
        case 39:case 41:case 43:case 45:case 47:case 49:case 51:case 53:case 55:
            return 19+(p.type-39)/2;
        default:return 0;
    }
}
int hex_column(const TwoDA& table,std::size_t row,const char* column) {
    Text t=table.get(row,column);
    if(t.empty()) return 0;
    const bool hex=t.substr(0,2)=="0x";
    if(hex)t.remove_prefix(2);
    int result=0;
    if(!t.empty()) std::from_chars(t.data(),t.data()+t.size(),result,hex?16:10);
    return result;
}
bool valid_row(const TwoDA& table,int row) {
    return row>=0 && static_cast<std::size_t>(row)<table.rows();
}
struct Tables {
    TwoDA spells, feats, skills, poison, shields, force_adjust, ranges;
    explicit Tables(const Resources& db):spells(db.table("spells")),feats(db.table("feat")),
        skills(db.table("skills")),poison(db.table("poison")),shields(db.table("forceshields")),
        force_adjust(db.table("forceadjust")),ranges(db.table("ranges")) {}
    bool castable(int spell,std::uint32_t mask) const {
        if(!valid_row(spells,spell) || !spells.get(spell,"forcepassive").empty())return false;
        const auto required=static_cast<std::uint32_t>(hex_column(spells,spell,"requireitemmask"));
        const auto forbidden=static_cast<std::uint32_t>(hex_column(spells,spell,"forbiditemmask"));
        return (!required || (mask&required)) && !(mask&forbidden);
    }
    Talent talent(int type,int id) const {
        const auto& tab=type==0?spells:type==1?feats:skills;
        if(type<0 || type>2 || !valid_row(tab,id)) return {};
        return {type,id,hex_column(tab,id,"category"),tab.integer(id,"maxcr",0)};
    }
};

bool includes(const std::vector<int>& list,int value) {
    return std::find(list.begin(),list.end(),value)!=list.end();
}
bool knows(const Entity& actor,int spell) {
    if(includes(actor.special_powers,spell))return true;
    for(const auto& cls:actor.classes) if(includes(cls.powers,spell))return true;
    return false;
}
// The healing and droid AI asks for a spell talent even when its source
// is an item. Recheck ownership on execution since a queued cast may have
// spent the last charge, or its carrier may have changed equipment.
int item_talent(const Campaign& game,const Entity& actor,const Entity& item) {
    if(item.owner!=actor.id)return -1;
    const int spell=item_power(item);
    // Recovery Stim always heals the player party in k_sup_healing.
    if(spell<0 || spell==129)return -1;
    const auto& base=game.gear.base(item.item.base_item);
    // Companions can operate their own equipped devices. Keep the party's
    // shared consumables available for explicit player commands.
    if(!item.equipped && (base.mask||game.party_member(actor.id)))return -1;
    if((base.race==1 && actor.race!=6) || (base.race==2 && actor.race!=5))return -1;
    return spell;
}
Id talent_source(const Campaign& game,const Entity& actor,int spell) {
    for(auto id:actor.inventory)
        if(auto item=game.get(id);item && item_talent(game,actor,*item)==spell)return id;
    return 0;
}
bool has(const Campaign& game,const Entity& actor,int kind,int id) {
    if(kind==0) return knows(actor,id);
    if(kind==1) return includes(actor.feats,id) || includes(game.gear.stats(game,actor).feats,id);
    return kind==2 && id>=0 && id<8 && actor.skills[id]>0;
}
int mod(int score) { return ability_mod(static_cast<Byte>(std::clamp(score,0,255))); }
int rating(const Entity& actor,const EquipmentStats& gear,const EffectStats& stats,int ability) {
    if(ability<0 || ability>=6) return 0;
    return std::clamp(actor.abilities[ability]+gear.abilities[ability]+stats.abilities[ability],1,255);
}
int saving_throw(const Campaign& game,const Entity& actor,const EffectStats& stats,int which) {
    auto gear=game.gear.stats(game,actor);
    const int attr=which==0?Con:which==1?Dex:Wis;
    int value=actor.save_bonus[which]+gear.saves[which]+stats.saves[which]+mod(rating(actor,gear,stats,attr));
    for(auto& cls:actor.classes) {
        if(cls.id<0 || static_cast<std::size_t>(cls.id)>=game.rules.classes.size() || cls.level<1) continue;
        auto b=game.rules.classes[cls.id].bonuses(static_cast<unsigned>(cls.level));
        value+=as_signed(which==0?b.fortitude:which==1?b.reflex:b.will);
    }
    return value;
}
int skill_rank(const Campaign& game,const Entity& actor,const EquipmentStats& gear,
               const EffectStats& active,int skill,bool& usable){
    int total=actor.skills[skill]+gear.skills[skill]+active.skills[skill];
    usable=true;
    if(static_cast<std::size_t>(skill)<game.rules.skills.size()){
        const auto& rule=game.rules.skills[skill];
        if(total<=0&&!rule.untrained){usable=false;return -1;}
        total+=mod(rating(actor,gear,active,rule.ability));
    }
    return total;
}
int roll(Campaign& game,int sides) {
    return 1+static_cast<int>(game.rng()%static_cast<unsigned>(sides));
}
int bonus(Campaign& game,int index) {
    constexpr int sides[]={4,6,8,10,6};
    if(index>=6 && index<=10) return roll(game,sides[index-6])+(index==10?roll(game,6):0);
    return std::clamp(index,0,1000);
}
int save_immunity(int reason) {
    switch(reason) {
        case 2:return 30;
        case 4:return 32;
        case 5:return 3;
        case 8:return 4;
        case 10:return 1;
        case 12:return 2;
        case 14:return 5;
        case 18:return 6;
        default:return 0;
    }
}
} // namespace

struct Effects::State {
    std::unique_ptr<Tables> tables;
    std::map<Id,std::vector<Part>> templates;
    std::map<Id,Instance> applied;
    std::map<Id,std::vector<Id>> actors;
    // Rebuilt lazily after a module change or restore. Only the active
    // area is in Campaign::entities, but cached actors retain their IDs.
    std::set<Id> cached;
    std::string scene;
    std::map<Id,std::deque<Id>> cursors;
    std::map<Id,Talent> talents;
    std::map<std::pair<int,int>,Id> by_talent;
    std::map<Id,Power> spell_events,last_cast,last_hit,contexts;
    std::map<Id,int> failure,last_feat;
    Id next=1;
    static constexpr std::size_t batch=512;
    std::size_t sweep_after=batch;

    const Tables& rules(const Campaign& game) {
        if(!tables) tables=std::make_unique<Tables>(*game.db);
        return *tables;
    }
    Id make() {
        if(next==std::numeric_limits<Id>::max()) throw ncs::Error("Effect handle space exhausted");
        return next++;
    }
    Id talent(Talent t) {
        if(t.type<0 || t.id<0) return 0;
        auto& id=by_talent[{t.type,t.id}];
        if(!id){id=make();talents[id]=t;}
        return id;
    }
    std::vector<Part> recipe(Id id) const {
        auto a=templates.find(id);
        if(a!=templates.end()) return a->second;
        auto i=applied.find(id);
        if(i!=applied.end()) return {i->second.part};
        return {};
    }
    const Part* first(Id id) const {
        auto a=templates.find(id);
        if(a!=templates.end()&&!a->second.empty()) return &a->second.front();
        auto i=applied.find(id);
        return i==applied.end()?nullptr:&i->second.part;
    }
    const std::vector<Id>& list(Id id) const {
        static const std::vector<Id> empty;
        auto it=actors.find(id);
        return it==actors.end()?empty:it->second;
    }
    bool immune(const Campaign& game,Id target,int kind) const {
        if(!kind)return false;
        auto actor=game.get(target);
        if(actor && game.gear.stats(game,*actor).immune(kind))return true;
        for(auto h:list(target)) {
            const auto& p=applied.at(h).part;
            if(p.type==15 && p.number()==kind) return true;
        }
        return false;
    }
    bool blocked(const Campaign& game,Id target,const std::vector<Part>& parts) const {
        for(const auto& part:parts) {
            if(immune(game,target,immunity(part))) return true;
            if(part.spell>=0) for(auto h:list(target)) {
                const auto& spell=applied.at(h).part;
                if(spell.type==73 && (spell.number()==part.spell || spell.number()==-1)) return true;
            }
        }
        return false;
    }
    void remove(Id target,Id handle,Campaign* game=nullptr) {
        auto pos=applied.find(handle);
        if(pos==applied.end() || pos->second.target!=target) return;
        Id group=pos->second.group;
        auto& ids=actors.at(target);
        ids.erase(std::remove_if(ids.begin(),ids.end(),[&](Id id) {
            if(applied.at(id).group!=group)return false;
            if(game && applied.at(id).part.type==62)++game->model_revision;
            applied.erase(id);
            return true;
        }),ids.end());
        if(ids.empty()){actors.erase(target);cached.erase(target);}
    }
    void apply(Effects& owner,Campaign& game,Id target,Id handle,int mode,float seconds);
    void attach(Campaign& game,Instance instance);
    void collect(Campaign& game);
};

Effects::Effects():state_(std::make_unique<State>()) {}
Effects::~Effects()=default;
CharacterStats Effects::examine(const Campaign& game,const Entity& actor) const {
    CharacterStats out;
    const auto gear=game.gear.stats(game,actor);
    out.active=stats(actor.id);
    for(int i=0;i<6;++i)out.scores[i]=rating(actor,gear,out.active,i);
    for(int i=0;i<8;++i)out.skills[i]=skill_rank(game,actor,gear,out.active,i,out.usable[i]);
    for(int i=0;i<3;++i)out.saves[i]=saving_throw(game,actor,out.active,i);
    int dex=mod(out.scores[Dex]);
    if(out.active.disabled)dex=std::min(0,dex);
    if(gear.dex_cap>=0)dex=std::min(dex,gear.dex_cap);
    out.defense=10+actor.natural_ac+gear.armor+out.active.armor+dex;
    return out;
}
std::size_t Effects::count(Id target) const {return state_->list(target).size();}
int Effects::disguise(Id target) const {
    const auto& ids=state_->list(target);
    for(auto it=ids.rbegin();it!=ids.rend();++it) {
        const auto& part=state_->applied.at(*it).part;
        if(part.type==62 && !part.args.empty())return part.number();
    }
    return -1;
}
bool Effects::has_spell(Id target,int spell) const {
    for(auto id:state_->list(target)){
        int active=state_->applied.at(id).part.spell;
        if(active>=0 && (spell==-1||active==spell))return true;
    }
    return false;
}
void Effects::clear(Id target) {
    auto& s=*state_;
    for(auto id:s.list(target))s.applied.erase(id);
    s.actors.erase(target);
    s.cursors.erase(target);
}

EffectStats Effects::stats(Id actor) const {
    EffectStats result;
    const auto& s=*state_;
    for(auto id:s.list(actor)) {
        const auto& instance=s.applied.at(id);
        const auto& p=instance.part;
        const int a=std::clamp(p.number(),-1000,1000), b=std::clamp(p.number(1),-1000,1000);
        switch(p.type) {
            case 9:result.temporary_hp+=instance.pool;break;
            case 11:result.rooted=true;break;
            case 24:case 25:case 27:case 29:case 30:result.disabled=true;break;
            case 31:
                result.poisoned=true;
                for(std::size_t j=0;j<6;++j)result.abilities[j]-=instance.penalty[j];
                break;
            case 36:result.speed+=.5f;++result.attacks;break;
            case 38:case 39:
                if(a>=0 && a<6)result.abilities[a]+=p.type==38?b:-b;
                break;
            case 40:case 41:result.attack+=p.type==40?a:-a;break;
            case 42:case 43:result.damage+=p.type==42?a:-a;break;
            case 46:case 47:
                result.armor+=p.type==46?a:-a;
                if(p.type==47) {
                    int tier=p.feat==8 || p.feat==31?1:p.feat==19 || p.feat==20?2:
                             p.feat==81 || p.feat==77?3:0;
                    result.critical_tier=std::max(result.critical_tier,tier);
                }
                break;
            case 48:case 49:result.speed+=(p.type==48?a:-a)*.01f;break;
            case 50:case 51:
                for(int j=0;j<3;++j)if(a==0 || a==j+1)result.saves[j]+=p.type==50?b:-b;
                break;
            case 52:case 53:result.resistance+=p.type==52?a:-a;break;
            case 54:case 55:if(a>=0 && a<8)result.skills[a]+=p.type==54?b:-b;break;
            case 56:case 57:result.invisible=true;break;
            case 64:case 65:result.see_invisible=true;break;
            case 71:result.miss_chance=std::max(result.miss_chance,a);break;
            case 72:result.concealment=std::max(result.concealment,a);break;
            case 74:result.assured_hit=true;break;
            case 78:result.assured_deflection=true;break;
            default:
                if(p.name=="EffectTemporaryForcePoints")result.temporary_force+=instance.pool;
                if(p.name=="EffectModifyAttacks")result.attacks+=a;
                if(p.name=="EffectBlasterDeflectionIncrease")result.deflection+=a;
                if(p.name=="EffectBlasterDeflectionDecrease")result.deflection-=a;
                break;
        }
    }
    result.speed=std::clamp(result.speed,.05f,3.f);
    result.attacks=std::clamp(result.attacks,-1,5);
    return result;
}

void Effects::active_visuals(std::vector<ActiveVisual>& out) const {
    out.clear();
    for(const auto& [key,entry]:state_->applied) {
        const auto& p=entry.part;
        ActiveVisual effect{key,entry.target,p.creator};
        if(p.name=="EffectForceShield") effect.shield=p.number();
        else if(p.type==75 || p.type==21) {
            effect.effect=p.number();
            if(p.type==21 && p.args.size()>1) effect.source=p.args[1].object;
        } else if(p.type==56 || p.type==57) effect.effect=2001;
        else if(p.name=="EffectChoke") effect.posture="choke";
        else if(p.name=="EffectWhirlWind") effect.posture="whirlwind";
        else if(p.name=="EffectKnockdown" || p.name=="EffectForcePushed") effect.posture="prone";
        else if(p.name=="EffectDroidStun") effect.posture="disabled";
        else if(p.type==25) effect.posture=p.name=="EffectFrightened"?"fear":"horror";
        else if(p.type==27) effect.posture="paralyzed";
        else if(p.type==29 || p.type==24) effect.posture="spasm";
        else if(p.type==30) effect.posture="sleep";
        else continue;
        out.push_back(effect);
    }
}

int Effects::absorb(Id victim,int amount,int damage_type,int damage_power) {
    auto& s=*state_;
    if(amount<=0 || s.list(victim).empty())return std::max(amount,0);
    int percent=0;
    for(auto id:s.list(victim)) {
        const auto& p=s.applied.at(id).part;
        if((p.type==44 || p.type==45) && (p.number()&damage_type))
            percent+=(p.type==44?1:-1)*std::clamp(p.number(1),0,100);
    }
    amount=static_cast<int>(static_cast<long long>(std::min(amount,10000000))*
                            (100-std::clamp(percent,-100,100))/100);
    std::vector<Id> depleted;
    for(auto id:s.list(victim)) {
        auto& instance=s.applied.at(id);
        if(instance.limit<=0 || !(instance.mask&damage_type)) continue;
        if(instance.part.type==7 && damage_power>=instance.part.number(1)) continue;
        if(instance.vulnerable&damage_type)amount=std::min(10000000,amount*2);
        int used=std::min(amount,instance.limit);
        if(instance.pool>=0) {
            used=std::min(used,instance.pool);
            instance.pool-=used;
            if(!instance.pool)depleted.push_back(id);
        }
        amount-=used;
    }
    for(auto id:s.list(victim)) {
        auto& instance=s.applied.at(id);
        if(instance.part.type!=9 || amount<=0)continue;
        int used=std::min(amount,instance.pool);
        amount-=used; instance.pool-=used;
        if(!instance.pool)depleted.push_back(id);
    }
    for(auto id:depleted)s.remove(victim,id);
    return amount;
}

void Effects::State::attach(Campaign& game,Instance entry) {
    const auto& p=entry.part;
    if(p.type==62)++game.model_revision;
    if(p.type==9 || p.name=="EffectTemporaryForcePoints")entry.pool=std::max(0,p.number());
    if(p.type==1 || p.type==7) {
        entry.mask=p.type==1?p.number():7;
        entry.limit=std::max(0,p.number(p.type==1?1:0));
        entry.pool=p.number(2)>0?p.number(2):-1;
    }
    if(p.name=="EffectForceShield") {
        auto& tab=rules(game).shields;
        if(!valid_row(tab,p.number()))return;
        const auto index=static_cast<std::size_t>(p.number());
        entry.limit=tab.integer(index,"resistance",0);
        entry.mask=tab.integer(index,"damageflags",0);
        entry.vulnerable=tab.integer(index,"vulnerflags",0);
        entry.pool=tab.integer(index,"amount",0);
    }
    if(p.type==3 && p.args.size()>=2)
        entry.interval=std::clamp(p.args[1].f,.05f,86400.f);
    if(p.type==31) {
        auto& tab=rules(game).poison;
        if(!valid_row(tab,p.number()))return;
        const auto index=static_cast<std::size_t>(p.number());
        entry.interval=std::max(1,tab.integer(index,"period",3));
        entry.hp=std::clamp(tab.integer(index,"dam_hp",0),0,10000);
        entry.force=std::clamp(tab.integer(index,"dam_fp",0),0,10000);
        if(entry.duration!=1) {
            entry.duration=1;
            entry.remaining=std::clamp(tab.integer(index,"duration",30),1,86400);
        }
    }
    auto& ids=actors[entry.target];
    if(ids.size()>=1024 || applied.size()>=65536)throw ncs::Error("Too many live effects");
    auto id=make();
    applied.emplace(id,std::move(entry));
    ids.push_back(id);
}

void Effects::State::apply(Effects& owner,Campaign& game,Id target,Id handle,int mode,float seconds) {
    auto e=game.get(target);
    auto parts=recipe(handle);
    if(!e || parts.empty() || blocked(game,target,parts))return;
    if(mode<0 || mode>2 || !std::isfinite(seconds))throw ncs::Error("Invalid effect duration");
    const auto group=make();
    for(auto p:parts) {
        const int value=p.number();
        auto& n=p.name;
        if(n=="EffectForceFizzle"||n=="EffectForceResisted"){
            // These are instantaneous combat events. The PC visualeffects
            // table supplies the programmed effect and impact sound.
            const bool resisted=n=="EffectForceResisted";
            const Id caster=resisted&&!p.args.empty()?p.args.front().object:p.creator;
            if(owner.visual)owner.visual(target,resisted?4037:4036,0.f,caster);
            continue;
        }
        if((p.type==75 || p.type==21) && owner.visual) {
            const auto source=p.type==21 && p.args.size()>1?p.args[1].object:p.creator;
            owner.visual(target,value,mode==1?seconds:mode==2?-1.f:0.f,source);
        }
        if(p.type==76) {
            // EffectLightsaberThrow is attached to the thrower. The script
            // supplies the ordered targets, then signals their SpellCastAt
            // handlers. TLK 1248 and 1204 specify 1d6 per two levels.
            const auto dice=std::clamp(e->level()/2,1,10);
            constexpr int energy=4096;
            std::set<Id> struck{target};
            auto previous=e->pose;
            for(std::size_t i=0;i<3 && i<p.args.size();++i) {
                auto victim=game.get(p.args[i].object);
                if(!victim || victim->dying || !victim->active || !struck.insert(victim->id).second)break;
                if(i && std::hypot(victim->pose.x-previous.x,victim->pose.y-previous.y)>5.f)break;
                previous=victim->pose;
                int amount=0;
                for(int die=0;die<dice;++die)amount+=roll(game,6);
                amount=game.gear.stats(game,*victim,e).resist(amount,energy);
                amount=owner.absorb(victim->id,amount,energy);
                game.damage(victim->id,game.adjusted_damage(victim->id,amount),target,energy);
            }
        }
        if(n=="EffectHeal") {
            if(!e->dying)e->hp=std::min(e->max_hp,e->hp+std::max(value,0));
        } else if(n=="EffectDamage") {
            int remaining=game.gear.stats(game,*e).resist(value,p.number(1));
            game.damage(target,game.adjusted_damage(target,owner.absorb(target,remaining,p.number(1),p.number(2))),p.creator,p.number(1));
        } else if(n=="EffectDeath") {
            game.damage(target,e->hp+std::max(0,e->hardness),p.creator,8);
        } else if(n=="EffectResurrection") {
            e->dying=false; e->hp=e->max_hp; e->killed_by=0; e->animation=-1; e->anim_time=0;
        } else if(n=="EffectHealForcePoints") {
            e->force=std::min(e->max_force,e->force+std::max(value,0));
        } else if(n=="EffectDamageForcePoints" || n=="EffectForceDrain") {
            e->force=std::max(0,e->force-std::max(value,0));
        } else if(n=="EffectDispelMagicAll" || n=="EffectDispelMagicBest") {
            auto current_ids=list(target);
            for(auto id:current_ids) {
                const auto* effect=first(id);
                if(!effect || effect->subtype!=8)continue;
                remove(target,id,&game);
                if(n=="EffectDispelMagicBest")break;
            }
        } else if(n=="EffectForcePushTargeted" && !p.args.empty()) {
            auto pos=game.locations.find(p.args.front().object);
            if(pos!=game.locations.end())e->pose=pos->second;
        } else if(n=="EffectForceJump" && !p.args.empty()) {
            if(auto other=game.get(p.args.front().object))e->pose=other->pose;
        } else if((mode!=0 && (mode!=1 || seconds>0)) || p.type==31) {
            if(p.type==42 || p.type==43) {
                if(!p.args.empty())p.args[0]=V::integer(bonus(game,value));
            }
            Instance inst;
            inst.part=std::move(p); inst.group=group; inst.target=target;
            inst.duration=mode; inst.remaining=seconds;
            attach(game,std::move(inst));
        }
        if(!game.get(target))break;
    }
}

// Run only between scripts. At this point engine values may survive in
// queued calls, in a suspended VM stack, or in another engine value.
// Entity and effect handles can have the same number, so follow the type,
// and never recycle the number of a discarded temporary.
void Effects::State::collect(Campaign& game) {
    auto pending=[&]{
        return templates.size()+spell_events.size()+game.events.size()+game.locations.size();
    };
    if(pending()<sweep_after)return;

    std::set<Id> effects,events,locations;
    std::vector<Id> visit;
    auto mark=[&](const std::vector<V>& args){
        for(const auto& value:args) {
            auto id=value.object;
            if(!id)continue;
            if(value.kind==K::Effect && effects.insert(id).second)visit.push_back(id);
            if(value.kind==K::Event)events.insert(id);
            if(value.kind==K::Location)locations.insert(id);
        }
    };
    auto inspect=[&](const auto& queue){
        for(const auto& job:queue) {
            mark(job.args);
            mark(ncs::captured(job.action));
        }
    };
    inspect(game.timers);
    inspect(game.interface_queue);
    for(const auto& pair:game.queues)inspect(pair.second);
    for(const auto& pair:applied)mark(pair.second.part.args);
    while(!visit.empty()) {
        auto found=templates.find(visit.back());
        visit.pop_back();
        if(found!=templates.end())for(const auto& part:found->second)mark(part.args);
    }
    auto expired=[&events](const auto& pair){return !events.count(pair.first);};
    std::erase_if(game.events,expired);
    std::erase_if(spell_events,expired);
    for(auto map:{&spell_events,&last_cast,&last_hit,&contexts})
        for(const auto& pair:*map)if(pair.second.location)locations.insert(pair.second.location);
    std::erase_if(game.locations,[&](const auto& pair){return !locations.count(pair.first);});
    std::erase_if(templates,[&](const auto& pair){return !effects.count(pair.first);});
    std::erase_if(cursors,[](const auto& pair){return pair.second.empty();});
    sweep_after=pending()+batch;
}

void Effects::tick(Campaign& game,float seconds) {
    if(!std::isfinite(seconds) || seconds<=0)return;
    auto& s=*state_;
    if(s.scene!=game.code){s.cached.clear();s.scene=game.code;}
    if(!game.depth && !s.contexts.empty()) {
        std::set<Id> retained;
        for(const auto& task:game.timers)retained.insert(task.event.power);
        for(const auto& [actor,queue]:game.queues) {
            (void)actor;
            for(const auto& task:queue)retained.insert(task.event.power);
        }
        for(auto it=s.contexts.begin();it!=s.contexts.end();) {
            if(!retained.count(it->first))it=s.contexts.erase(it);
            else ++it;
        }
    }
    if(!game.depth)s.collect(game);
    struct Hit {Id target,creator;int amount;};
    std::vector<Hit> hits;
    std::vector<std::pair<Id,Id>> expired;
    for(auto& [id,entry]:s.applied) {
        auto actor=game.get(entry.target);
        if(!actor && !s.cached.count(entry.target)) {
            bool kept=std::any_of(game.persistent.begin(),game.persistent.end(),[&](const auto& area){
                auto found=area.second.find(entry.target);
                return found!=area.second.end() && !found->second.removed;
            });
            if(!kept){expired.emplace_back(entry.target,id);continue;}
            s.cached.insert(entry.target);
        }
        const auto& p=entry.part;
        double elapsed=seconds;
        if(entry.duration==1) {
            elapsed=std::min(elapsed,entry.remaining);
            entry.remaining-=elapsed;
            if(entry.remaining<=1e-6)expired.emplace_back(entry.target,id);
        }
        // Temporary effects can expire while away. Never run hit or
        // regeneration pulses against a target outside the loaded area.
        if(!actor || entry.interval<=0 || actor->dying)continue;
        entry.phase+=elapsed;
        const int pulses=static_cast<int>(std::clamp(std::floor((entry.phase+1e-7)/entry.interval),0.0,1024.0));
        if(!pulses)continue;
        entry.phase=std::max(0.0,entry.phase-entry.interval*pulses);
        if(p.type==3)actor->hp=std::min(actor->max_hp,actor->hp+pulses*std::clamp(p.number(),0,10000));
        if(p.type==31) {
            if(entry.hp)hits.push_back({entry.target,p.creator,entry.hp*pulses});
            actor->force=std::max(0,actor->force-entry.force*pulses);
            const auto& tab=s.rules(game).poison;
            constexpr const char* columns[]={"dam_str","dam_dex","dam_con","dam_int","dam_wis","dam_chr"};
            for(std::size_t j=0;j<6;++j) {
                const int penalty=std::clamp(tab.integer(p.number(),columns[j],0),0,100);
                entry.penalty[j]=std::min(255,entry.penalty[j]+penalty*pulses);
            }
        }
    }
    for(auto pair:expired)s.remove(pair.first,pair.second,&game);
    // User scripts can add or remove effects recursively during a damage event.
    for(auto h:hits)if(auto actor=game.get(h.target)) {
        int remaining=game.gear.stats(game,*actor).resist(h.amount,8);
        game.damage(h.target,game.adjusted_damage(h.target,absorb(h.target,remaining,8)),h.creator,8);
    }
}

void Effects::on_hit(Campaign& game,Id attacker,Id victim,const WeaponStats& weapon) {
    auto actor=game.get(attacker),target=game.get(victim);
    if(!actor || !target || target->dying || target->kind!=ObjectKind::Creature)return;
    auto& s=*state_;
    auto saved=[&](int dc,int reason) {
        int mod=saving_throw(game,*target,stats(victim),0)+game.gear.stats(game,*target).save_modifier(reason);
        int die=roll(game,20);
        return die==20 || (die>1 && die+mod>=dc);
    };
    auto attach=[&](const char* name,int rounds,std::vector<V> args={}) {
        Instance entry;
        entry.part.name=name;
        entry.part.type=base_type(name);
        entry.part.creator=attacker;
        entry.part.args=std::move(args);
        if(s.immune(game,victim,immunity(entry.part)))return;
        entry.target=victim;
        entry.group=s.make();
        entry.duration=rounds>0?1:2;
        entry.remaining=3.0*rounds;
        s.attach(game,std::move(entry));
    };
    // All three Critical Strike / Sniper Shot tiers test Fortitude on a
    // successful hit. Only the threat range changes at later tiers.
    auto buff=stats(attacker);
    if(buff.critical_tier) {
        int ability=weapon.ranged?Int:Str;
        int score=rating(*actor,game.gear.stats(game,*actor),buff,ability);
        if(!saved(actor->level()+mod(score),0))attach("EffectStunned",2);
    }
    for(auto& prop:weapon.on_hit) {
        if(prop.chance<100 && roll(game,100)>prop.chance)continue;
        const int reason=prop.subtype==7?12:prop.subtype==2?18:prop.subtype==10?4:0;
        if(saved(prop.dc,reason))continue;
        switch(prop.subtype) {
        case 1:attach("EffectStunned",std::max(1,prop.rounds));break;
        case 2:attach("EffectParalyze",std::max(1,prop.rounds));break;
        case 6:attach("EffectAbilityDecrease",2,{V::integer(prop.parameter),V::integer(1)});break;
        case 7:attach("EffectPoison",0,{V::integer(prop.parameter)});break;
        case 10:
            if(!s.immune(game,victim,32))game.damage(victim,target->hp+std::max(0,target->hardness),attacker,8);
            return;
        }
    }
}

bool Effects::spell_talent(Id handle) const {
    auto it=state_->talents.find(handle);
    return it!=state_->talents.end()&&it->second.type==0;
}
bool Effects::talent_in_range(const Campaign& game,Id handle,const Pose& from,const Pose& to) const {
    const auto it=state_->talents.find(handle);
    return it!=state_->talents.end()&&it->second.type==0&&spell_in_range(game,it->second.id,from,to);
}
bool Effects::spell_in_range(const Campaign& game,int spell,const Pose& from,const Pose& to) const {
    const auto& rules=state_->rules(game);
    if(!valid_row(rules.spells,spell))return false;
    if(rules.spells.get(spell,"forcehostile").empty())return true;
    // spells.2da uses a letter, while ranges.2da stores the distance in
    // metres. A talent can be chosen while the target is still running.
    const auto& key=rules.spells.get(spell,"range");
    int row=key=="S"?2:key=="M"?3:key=="L"?4:key=="W"?19:-1;
    if(row<0)return true;
    const int limit=rules.ranges.integer(row,"primaryrange",row==2?10:row==4?28:15);
    if(std::hypot(to.x-from.x,to.y-from.y,to.z-from.z)>limit)return false;
    return !game.line_of_sight || game.line_of_sight(from,to);
}
bool Effects::equipment_allows(const Campaign& game,const Entity& caster,int spell) const {
    return state_->rules(game).castable(spell,game.gear.stats(game,caster).casting_mask);
}
int Effects::cost(const Campaign& game,const Entity& caster,int spell) const {
    const auto& rules=state_->rules(game);
    const auto& tab=rules.spells;
    if(!valid_row(tab,spell))return 0;
    const int base=std::clamp(tab.integer(spell,"forcepoints",0),0,10000);
    const auto& side=tab.get(spell,"goodevil");
    if(!base || (side!="G" && side!="E"))return base;
    // ForceAdjust has the neutral row in the center. Count complete
    // ten-point steps away from 50, treating both directions symmetrically.
    int row=5+(std::clamp(caster.alignment,0,100)-50)/10;
    if(!valid_row(rules.force_adjust,row))return base;
    const auto& text=rules.force_adjust.get(row,side=="G"?"goodcost":"evilcost");
    double factor=1;
    auto parse=std::from_chars(text.data(),text.data()+text.size(),factor);
    if(parse.ec!=std::errc{} || parse.ptr!=text.data()+text.size() ||
       !std::isfinite(factor) || factor<=0 || factor>100)return base;
    return std::max(1,static_cast<int>(factor*base));
}

bool Effects::cast(Campaign& game,Id caster,Id target,int spell,bool cheat,Id location,int meta,Id item) {
    auto& s=*state_;
    auto actor=game.get(caster);
    if(!actor || actor->dying)return false;
    const auto& tab=s.rules(game).spells;
    if(!valid_row(tab,spell) || (!cheat && !item && !knows(*actor,spell)))return false;
    const auto& script=tab.get(spell,"impactscript");
    if(script.empty() || !game.module.has(script,2010,game.db.get()))return false;
    const auto bonus_stats=stats(caster);
    const auto gear=game.gear.stats(game,*actor);
    if(!cheat && !item && !s.rules(game).castable(spell,gear.casting_mask))return false;
    if(!cheat && !item && (spell==49 || spell==4)) {
        auto victim=game.get(target);
        if(!victim || victim->dying || !victim->active)return false;
        auto distance=std::hypot(victim->pose.x-actor->pose.x,victim->pose.y-actor->pose.y);
        if(distance<5.f || distance>s.rules(game).ranges.integer(19,"primaryrange",15))return false;
    }
    const int cost=cheat || item?0:this->cost(game,*actor,spell);
    if(!cheat && !item && (bonus_stats.disabled || actor->force+bonus_stats.temporary_force<cost))return false;
    int still=cost;
    std::vector<Id> used;
    for(auto h:s.list(caster)) {
        auto& e=s.applied.at(h);
        if(e.part.name!="EffectTemporaryForcePoints" || !still)continue;
        int count=std::min(e.pool,still);
        e.pool-=count;still-=count;
        if(!e.pool)used.push_back(h);
    }
    for(auto h:used)s.remove(caster,h,&game);
    actor->force=std::max(0,actor->force-still);
    if(!location) {
        auto t=game.get(target);
        location=game.next_handle++;
        game.locations[location]=t?t->pose:actor->pose;
    }
    Power power;
    power.caster=caster;power.target=target;power.id=spell;power.meta=meta;
    power.location=location;power.item=item;
    power.dc=5+actor->level()+mod(rating(*actor,gear,bonus_stats,Wis))+mod(rating(*actor,gear,bonus_stats,Cha));
    if(!item && tab.integer(spell,"usertype")==1)power.dc+=gear.force_focus;
    power.harmful=!tab.get(spell,"forcehostile").empty();
    s.last_cast[caster]=power;
    s.failure[caster]=0;
    // Delayed and assigned actions keep the identity of the cast that issued
    // them, even when the same actor starts another cast before they fire.
    auto context=s.make();
    s.contexts[context]=power;
    actor->cooldown=std::max(actor->cooldown,3.f);
    if(casting) {
        auto dest=game.locations.find(location);
        casting(caster,target,spell,dest!=game.locations.end()?dest->second:actor->pose);
    }
    game.run(script,caster,{target,item,0,-1,context});
    return !s.failure[caster];
}

bool Effects::task(Campaign& game,const Task& task) {
    const auto& name=task.type;
    const auto& args=task.args;
    const auto owner=task.owner;
    auto& s=*state_;
    if(name=="ActionCastSpellAtObject" || name=="ActionCastSpellAtLocation") {
        const bool loc=name=="ActionCastSpellAtLocation";
        auto target=args.at(1).object;
        cast(game,owner,loc?0:target,args.at(0).i,args.at(3).i!=0,loc?target:0,args.at(2).i);
        return true;
    }
    if(name=="ActionCastFakeSpellAtObject" || name=="ActionCastFakeSpellAtLocation") {
        // A fake cast is presentation only. Spell rows and animation
        // constants are different namespaces in the script API.
        if(casting && args.size()>1) {
            const auto target=args.at(1).object;
            if(name=="ActionCastFakeSpellAtObject") {
                if(auto actor=game.get(target)) casting(owner,target,args.at(0).i,actor->pose);
            } else if(auto dest=game.locations.find(target);dest!=game.locations.end())
                casting(owner,0,args.at(0).i,dest->second);
        }
        return true;
    }
    if(name!="ActionUseTalentOnObject" && name!="ActionUseTalentAtLocation" && name!="ActionUseFeat")return false;
    auto actor=game.get(owner);
    if(!actor || actor->dying)return true;
    Talent t;
    if(name=="ActionUseFeat")t=s.rules(game).talent(1,args.at(0).i);
    else {
        auto it=s.talents.find(args.at(0).object);
        if(it==s.talents.end())return true;
        t=it->second;
    }
    const auto dest=args.at(1).object;
    const bool loc=name=="ActionUseTalentAtLocation";
    if(!has(game,*actor,t.type,t.id)){
        if(t.type==0 && !loc)
            if(auto item=talent_source(game,*actor,t.id))use_item(game,owner,item,dest);
        return true;
    }
    if(t.type==0)cast(game,owner,loc?0:dest,t.id,false,loc?dest:0);
    else if(t.type==1) {
        s.last_feat[owner]=t.id;
        auto& feat=s.rules(game).feats;
        int spell=feat.integer(t.id,"spellid",-1);
        if(spell>=0)cast(game,owner,loc?0:dest,spell,true,loc?dest:0);
        else {
            auto tag=feat.get(t.id,"label");
            int tier=tag.find("MASTER")!=std::string::npos?3:tag.find("IMPROVED")!=std::string::npos?2:1;
            Id group=s.make();
            auto add=[&](Text name,int value) {
                Instance inst;
                inst.part.name=name;inst.part.type=base_type(name);
                inst.part.args.push_back(V::integer(value));
                inst.part.feat=t.id;inst.part.creator=owner;
                inst.target=owner;inst.group=group;inst.duration=1;inst.remaining=3;
                s.attach(game,std::move(inst));
            };
            if(tag.find("FLURRY")!=std::string::npos || tag.find("RAPID_SHOT")!=std::string::npos ||
               tag=="MULTI_SHOT" || tag=="WHIRLWIND_ATTACK") {
                if(tag=="MULTI_SHOT" || tag=="WHIRLWIND_ATTACK")tier=3;
                add("EffectModifyAttacks",1);add("EffectAttackDecrease",tier==1?4:3-tier);
                add("EffectACDecrease",tier==1?4:4-tier);
            } else if(tag.find("POWER_ATTACK")!=std::string::npos || tag.find("POWER_BLAST")!=std::string::npos) {
                add("EffectAttackDecrease",3);add("EffectDamageIncrease",5*tier);
            } else if(tag.find("CRITICAL_STRIKE")!=std::string::npos || tag.find("SNIPER_SHOT")!=std::string::npos) {
                add("EffectACDecrease",5);
            }
            if(!loc && dest!=owner)game.attack(owner,dest);
        }
    } else if(!loc && t.type==2) {
        if(t.id==6)game.unlock_by(dest,owner);
        else game.interact(dest);
    }
    return true;
}


bool Effects::dispatch(Campaign& game,const ncs::Call& c,V& result) {
    auto& s=*state_;
    const auto context=s.contexts.find(game.context.power);
    const Power current=context==s.contexts.end()?Power{}:context->second;
    const auto n=c.name;
    const auto& args=c.args;
    auto obj=[&](std::size_t j=0){return args.at(j).object;};
    auto num=[&](std::size_t j=0){return args.at(j).i;};
    auto integer=[&](int v){result=V::integer(v);return true;};
    auto object=[&](Id id){result=V::obj(id);return true;};
    auto handle=[&](Id id){result=V::handle(c.result,id);return true;};
    if(n=="GetFirstEffect" || n=="GetNextEffect") {
        auto& queue=s.cursors[obj()];
        if(n=="GetFirstEffect") {
            const auto& list=s.list(obj());
            queue.assign(list.begin(),list.end());
        }
        while(!queue.empty()) {
            auto id=queue.front();queue.pop_front();
            if(s.applied.count(id))return handle(id);
        }
        return handle(0);
    }
    if(c.result==K::Effect) {
        std::vector<Part> parts;
        if(n=="EffectLinkEffects") {
            parts=s.recipe(obj(1));
            auto child=s.recipe(obj());
            if(child.size()+parts.size()>128)throw ncs::Error("Effect link depth");
            parts.insert(parts.end(),child.begin(),child.end());
        } else if(!args.empty() && args[0].kind==K::Effect) {
            parts=s.recipe(obj());
            for(auto& p:parts) {
                if(n=="SetEffectIcon")p.icon=num(1);
                if(n=="MagicalEffect")p.subtype=8;
                if(n=="SupernaturalEffect")p.subtype=16;
                if(n=="ExtraordinaryEffect")p.subtype=24;
                if(n=="VersusAlignmentEffect")p.alignment=num(2);
                if(n=="VersusRacialTypeEffect")p.race=num(1);
                if(n=="VersusTrapEffect")p.trap=true;
            }
        } else {
            if((n=="EffectConcealment" || n=="EffectMissChance") && (num()<1 || num()>100))return handle(0);
            if((n=="EffectHeal" || n=="EffectDamage" || n=="EffectTemporaryHitpoints") && num()<0)return handle(0);
            if(n=="EffectModifyAttacks" && num()>5)return handle(0);
            Part p;
            p.name=n; p.args=args; p.type=base_type(n);
            p.creator=c.self; p.spell=current.id; p.feat=current.feat;
            parts.push_back(std::move(p));
        }
        if(parts.empty())return handle(0);
        if(s.templates.size()>=65536)throw ncs::Error("Script effect limit");
        Id id=s.make();
        s.templates.emplace(id,std::move(parts));
        return handle(id);
    }
    if(n=="ApplyEffectToObject") {
        s.apply(*this,game,obj(2),obj(1),num(),args.at(3).f);
        return true;
    }
    if(n=="ApplyEffectAtLocation") {
        auto pos=game.locations.find(obj(2));
        if(pos==game.locations.end())return true;
        for(const auto& p:s.recipe(obj(1))) {
            if(p.type==75&&visual_at)visual_at(pos->second,p.number(),num()==1?args.at(3).f:num()==2?-1.f:0.f);
            if(p.type!=20)continue;
            ObjectSpawn area;
            area.kind=ObjectKind::Trigger;
            area.pose=pos->second;
            area.on_enter=p.args.at(1).s;area.on_heartbeat=p.args.at(2).s;area.on_exit=p.args.at(3).s;
            auto id=game.add(std::move(area));
            game.entities.at(id).owner=c.self;
            if(num()==1)game.timers.push_back({id,game.now+std::max(0.f,args.at(3).f),"DestroyObject",{},nullptr,{}});
        }
        return true;
    }
    if(n=="GetAreaOfEffectCreator") {
        auto area=game.get(obj());
        return object(area?area->owner:0);
    }
    if(n=="RemoveEffect"){s.remove(obj(),obj(1),&game);return true;}
    if(n=="ClearAllEffects"){if(disguise(c.self)>=0)++game.model_revision;clear(c.self);return true;}
    if(n=="GetIsEffectValid")return integer(s.first(obj())!=nullptr);
    if(n=="GetEffectType" || n=="GetEffectCreator" || n=="GetEffectSubType" ||
       n=="GetEffectDurationType" || n=="GetEffectSpellId") {
        auto p=s.first(obj());
        if(n=="GetEffectType")return integer(p?p->type:0);
        if(n=="GetEffectCreator")return object(p?p->creator:0);
        if(n=="GetEffectSubType")return integer(p?p->subtype:0);
        if(n=="GetEffectSpellId")return integer(p?p->spell:-1);
        auto hit=s.applied.find(obj());
        return integer(hit!=s.applied.end()?hit->second.duration:0);
    }
    if(n=="GetHasSpellEffect")return integer(has_spell(obj(1),num()));
    if(n=="GetHasFeatEffect") {
        for(auto h:s.list(obj(1))) {
            const auto& p=s.applied.at(h).part;
            int id=p.feat;
            if(id>=0 && (id==num() || num()==-1))return integer(1);
        }
        return integer(0);
    }
    if(n=="GetIsImmune")return integer(s.immune(game,obj(),num(1)));
    if(n=="GetIsLinkImmune")return integer(s.blocked(game,obj(),s.recipe(obj(1))));
    if(n=="GetIsPoisoned")return integer(stats(obj()).poisoned);
    if(n=="GetCurrentForcePoints" || n=="GetMaxForcePoints") {
        auto e=game.get(obj());
        return integer(!e?0:n=="GetMaxForcePoints"?e->max_force:e->force+stats(e->id).temporary_force);
    }
    if(n=="GetAbilityScore" || n=="GetAbilityModifier") {
        auto actor=game.get(obj(n=="GetAbilityScore"?0:1));
        int a=num(n=="GetAbilityScore"?1:0);
        if(!actor || a<0 || a>=6)return integer(0);
        int score=rating(*actor,game.gear.stats(game,*actor),stats(actor->id),a);
        return integer(n=="GetAbilityScore"?score:mod(score));
    }
    if(n=="GetSkillRank" || n=="GetHasSkill") {
        auto actor=game.get(obj(1));int skill=num();
        if(!actor || skill<0 || skill>=8)return integer(0);
        auto gear=game.gear.stats(game,*actor);
        auto active=stats(actor->id);
        if(n=="GetHasSkill")return integer(actor->skills[skill]+gear.skills[skill]+active.skills[skill]>0);
        bool usable;
        return integer(skill_rank(game,*actor,gear,active,skill,usable));
    }
    if(n=="GetHasFeat" || n=="GetHasSpell") {
        auto actor=game.get(obj(1));
        return integer(actor && has(game,*actor,n=="GetHasFeat"?1:0,num()));
    }
    if(n=="GetCasterLevel") {
        auto e=game.get(obj());
        if(!e)return integer(0);
        int level=0;
        for(auto& cls:e->classes)if(cls.id>=3 && cls.id<=5)level+=cls.level;
        return integer(level?level:e->level());
    }
    if(n=="FortitudeSave" || n=="ReflexSave" || n=="WillSave" ||
       n=="GetFortitudeSavingThrow" || n=="GetWillSavingThrow" || n=="GetReflexSavingThrow") {
        int index=n.find("Fortitude")!=Text::npos?0:n.find("Reflex")!=Text::npos?1:2;
        auto actor=game.get(obj());
        if(!actor)return integer(0);
        auto save=saving_throw(game,*actor,stats(actor->id),index);
        if(n[0]=='G')return integer(save);
        if(s.immune(game,actor->id,save_immunity(num(2))))return integer(2);
        save+=game.gear.stats(game,*actor).save_modifier(num(2));
        int d=roll(game,20);
        return integer(d==20 || (d!=1 && save+d>=num(1)));
    }
    if(n=="GetReflexAdjustedDamage"){
        auto actor=game.get(obj(1));
        int damage=std::max(0,num());
        if(!actor)return integer(damage);
        if(s.immune(game,actor->id,save_immunity(num(3))))return integer(0);
        int d=roll(game,20);
        int save=saving_throw(game,*actor,stats(actor->id),1)+game.gear.stats(game,*actor).save_modifier(num(3));
        return integer(d==20 || (d!=1 && save+d>=num(2)) ? damage/2 : damage);
    }
    if(n=="ResistForce") {
        auto source=game.get(obj()),target=game.get(obj(1));
        if(!source || !target)return integer(0);
        const auto dc=std::max(stats(target->id).resistance,game.gear.stats(game,*target).resistance);
        return integer(dc>0 && roll(game,20)+source->level()<dc);
    }
    if(n=="GetSpellId")return integer(current.id);
    if(n=="GetSpellSaveDC")return integer(current.dc);
    if(n=="GetMetaMagicFeat")return integer(current.meta);
    if(n=="GetSpellCastItem")return object(current.item);
    if(n=="GetSpellTargetObject")return object(current.target);
    if(n=="GetSpellTargetLocation")return handle(current.location);
    if(n=="GetSpellTarget" || n=="GetAttemptedSpellTarget") {
        auto it=s.last_cast.find(n=="GetSpellTarget"?obj():c.self);
        return object(it==s.last_cast.end()?0:it->second.target);
    }
    if(n=="GetLastSpellCaster" || n=="GetLastSpell" || n=="GetLastSpellHarmful") {
        auto hit=s.last_hit.find(c.self);
        if(n=="GetLastSpellCaster")return object(hit==s.last_hit.end()?0:hit->second.caster);
        if(n=="GetLastSpell")return integer(hit==s.last_hit.end()?-1:hit->second.id);
        return integer(hit==s.last_hit.end()?0:hit->second.harmful);
    }
    if(n=="GetLastForcePowerUsed") {
        auto hit=s.last_cast.find(obj());
        return integer(hit==s.last_cast.end()?-1:hit->second.id);
    }
    if(n=="GetLastCombatFeatUsed") {
        auto hit=s.last_feat.find(obj());
        return integer(hit==s.last_feat.end()?-1:hit->second);
    }
    if(n=="GetWasForcePowerSuccessful")return integer(!s.failure[obj()]);
    if(n=="SetForcePowerUnsuccessful"){s.failure[obj(1)]=num();return true;}
    if(n=="EventSpellCastAt") {
        Power event=current;
        event.caster=obj();event.id=num(1);event.harmful=num(2);
        auto id=game.next_handle++;s.spell_events[id]=event;
        return handle(id);
    }
    if(n=="SignalEvent") {
        auto it=s.spell_events.find(obj(1));
        if(it==s.spell_events.end())return false;
        auto target=game.get(obj());
        if(target) {
            auto power=it->second;
            power.target=target->id;
            s.last_hit[target->id]=power;
            game.run(target->on_spell,target->id,{power.caster,power.item});
        }
        return true;
    }
    if(n=="TalentSpell" || n=="TalentFeat" || n=="TalentSkill")
        return handle(s.talent(s.rules(game).talent(n=="TalentSpell"?0:n=="TalentFeat"?1:2,num())));
    if(n=="GetIsTalentValid" || n=="GetTypeFromTalent" || n=="GetIdFromTalent" ||
       n=="GetCategoryFromTalent" || n=="GetCreatureHasTalent") {
        auto it=s.talents.find(obj());
        if(n=="GetIsTalentValid")return integer(it!=s.talents.end());
        if(it==s.talents.end())return integer(n=="GetCreatureHasTalent"?0:-1);
        auto t=it->second;
        if(n=="GetTypeFromTalent")return integer(t.type);
        if(n=="GetIdFromTalent")return integer(t.id);
        if(n=="GetCategoryFromTalent")return integer(t.category);
        auto actor=game.get(obj(1));
        return integer(actor && (has(game,*actor,t.type,t.id) ||
                                  (t.type==0 && talent_source(game,*actor,t.id))));
    }
    if(n=="GetCreatureTalentRandom" || n=="GetCreatureTalentBest") {
        bool best=n=="GetCreatureTalentBest";
        auto actor=game.get(obj(best?2:1));
        if(!actor)return handle(0);
        const auto& table=s.rules(game);
        const auto gear=game.gear.stats(game,*actor);
        std::vector<Talent> candidates;
        auto include=[&](int kind,int id) {
            auto t=table.talent(kind,id);
            if(t.id<0 || !t.category)return;
            if(!matches_category(t.category,num()))return;
            auto inclusion=num(best?3:2);
            if(inclusion && kind!=2 && (hex_column(kind?table.feats:table.spells,id,"exclusion")&inclusion))return;
            if(best && ((num(1)>=0 && t.cr>num(1)) ||
                        (kind==num(4) && (id==num(5) || num(5)==-1))))return;
            if(kind==0 && (!table.castable(id,gear.casting_mask) ||
               cost(game,*actor,id)>actor->force+stats(actor->id).temporary_force))return;
            candidates.push_back(t);
        };
        for(const auto& cls:actor->classes) for(int id:cls.powers)include(0,id);
        for(int id:actor->special_powers)include(0,id);
        for(auto item:actor->inventory)if(auto source=game.get(item)){
            auto power=item_talent(game,*actor,*source);
            if(power>=0 && !knows(*actor,power))include(0,power);
        }
        for(int id:actor->feats)include(1,id);
        for(int id:gear.feats)include(1,id);
        for(int j=0;j<8;++j)if(actor->skills[j]>0)include(2,j);
        if(candidates.empty())return handle(0);
        if(best) {
            auto found=std::max_element(candidates.begin(),candidates.end(),[](Talent a,Talent b){return a.cr<b.cr;});
            return handle(s.talent(*found));
        }
        return handle(s.talent(candidates[game.rng()%candidates.size()]));
    }
    return false;
}

namespace {
constexpr std::size_t effect_limit=16*1024*1024;
void require_field(bool ok) {if(!ok)throw ncs::Error("Invalid saved effect data");}
struct Writer {
    ncs::Bytes b;
    void u(std::uint32_t n) {
        require_field(b.size()<=effect_limit-4);
        for(unsigned j=0;j<32;j+=8)b.push_back(static_cast<std::uint8_t>(n>>j));
    }
    void i(int n){u(static_cast<std::uint32_t>(n));}
    void count(std::size_t n){require_field(n<=65536);u(static_cast<std::uint32_t>(n));}
    void f(float f) {
        std::uint32_t n;
        std::memcpy(&n,&f,4);
        u(n);
    }
    void d(double val) {
        std::uint64_t n;
        std::memcpy(&n,&val,8);
        u(static_cast<std::uint32_t>(n));u(static_cast<std::uint32_t>(n>>32));
    }
    void text(Text s) {
        count(s.size());
        require_field(s.size()<=effect_limit-b.size());
        b.insert(b.end(),s.begin(),s.end());
    }
    void power(const Power& p) {
        u(p.caster);u(p.target);u(p.location);u(p.item);i(p.id);i(p.meta);i(p.dc);i(p.harmful);i(p.feat);
    }
    void part(const Part& p) {
        text(p.name);i(p.subtype);i(p.spell);i(p.feat);i(p.icon);i(p.race);i(p.alignment);u(p.creator);i(p.trap);
        count(p.args.size());
        for(const auto& arg:p.args) {
            u(static_cast<std::uint32_t>(arg.kind));
            switch(arg.kind) {
                case K::Int:i(arg.i);break;
                case K::Float:f(arg.f);break;
                case K::String:text(arg.s);break;
                case K::Vector:f(arg.v.x);f(arg.v.y);f(arg.v.z);break;
                default:u(arg.object);break;
            }
        }
    }
};
struct Reader {
    const ncs::Bytes& b;
    std::size_t pos=0;
    std::uint32_t u() {
        require_field(b.size()-pos>=4);
        std::uint32_t n=0;
        for(unsigned j=0;j<32;j+=8)n|=std::uint32_t(b[pos++])<<j;
        return n;
    }
    int i(){return static_cast<std::int32_t>(u());}
    std::uint32_t count(std::uint32_t limit=65536) {
        auto n=u();require_field(n<=limit);return n;
    }
    float f() {
        float result;
        auto bits=u();std::memcpy(&result,&bits,4);
        require_field(std::isfinite(result));
        return result;
    }
    double d() {
        double result;
        std::uint64_t bits=u();
        bits|=std::uint64_t(u())<<32;
        std::memcpy(&result,&bits,8);
        require_field(std::isfinite(result) && result>=0);
        return result;
    }
    std::string text(std::uint32_t limit=65535) {
        auto n=count(limit);
        require_field(b.size()-pos>=n);
        auto first=b.begin()+pos;pos+=n;
        return std::string(first,first+n);
    }
    Power power() {return {u(),u(),u(),u(),i(),i(),i(),i(),i()};}
    Part part(const ncs::Actions& commands) {
        Part p;
        p.name=text(128);p.type=base_type(p.name);
        p.subtype=i();p.spell=i();p.feat=i();p.icon=i();p.race=i();p.alignment=i();p.creator=u();p.trap=i()!=0;
        auto fn=commands.find(p.name);
        require_field(fn>=0);
        const auto& sig=commands.at(static_cast<std::size_t>(fn));
        auto n=count(32);
        require_field(sig.result==K::Effect && n<=sig.args.size());
        for(std::size_t j=0;j<n;++j) {
            const auto kind=sig.args[j];
            require_field(u()==static_cast<std::uint32_t>(kind));
            switch(kind) {
                case K::Int:p.args.push_back(V::integer(i()));break;
                case K::Float:p.args.push_back(V::real(f()));break;
                case K::String:p.args.push_back(V::string(text()));break;
                case K::Vector: {
                    float x=f();float y=f();float z=f();
                    p.args.push_back(V::vector(x,y,z));break;
                }
                default:p.args.push_back(V::handle(kind,u()));break;
            }
        }
        require_field(p.name!="EffectAreaOfEffect" || n==4);
        return p;
    }
};
} // namespace

ncs::Bytes Effects::serialize() const {
    const auto& s=*state_;
    Writer w;
    w.u(0x31465845);w.u(s.next);
    w.count(s.templates.size());
    for(const auto& [id,parts]:s.templates) {
        w.u(id);w.count(parts.size());
        for(const auto& p:parts)w.part(p);
    }
    w.count(s.applied.size());
    for(const auto& [id,e]:s.applied) {
        w.u(id);w.u(e.target);w.u(e.group);w.part(e.part);
        w.i(e.duration);w.d(e.remaining);w.d(e.interval);w.d(e.phase);
        w.i(e.limit);w.i(e.pool);w.i(e.mask);w.i(e.vulnerable);w.i(e.hp);w.i(e.force);
        for(int penalty:e.penalty)w.i(penalty);
    }
    w.count(s.cursors.size());
    for(const auto& [target,queue]:s.cursors) {
        w.u(target);w.count(queue.size());
        for(auto id:queue)w.u(id);
    }
    w.count(s.talents.size());
    for(const auto& [id,t]:s.talents) {
        w.u(id);w.i(t.type);w.i(t.id);w.i(t.category);w.i(t.cr);
    }
    for(auto map:{&s.spell_events,&s.last_cast,&s.last_hit,&s.contexts}) {
        w.count(map->size());
        for(const auto& [id,power]:*map){w.u(id);w.power(power);}
    }
    for(auto map:{&s.failure,&s.last_feat}) {
        w.count(map->size());
        for(const auto& [id,value]:*map){w.u(id);w.i(value);}
    }
    return std::move(w.b);
}

void Effects::deserialize(const ncs::Bytes& payload,const ncs::Actions& actions) {
    require_field(payload.size()<=effect_limit);
    Reader r{payload};
    auto temp=std::make_unique<State>();
    auto& s=*temp;
    require_field(r.u()==0x31465845);
    s.next=r.u();require_field(s.next>0);
    auto new_id=[&]{
        auto id=r.u();
        require_field(id>0 && id<s.next && !s.templates.count(id) && !s.applied.count(id) && !s.talents.count(id));
        return id;
    };
    std::size_t total=0;
    for(auto n=r.count();n;--n) {
        auto id=new_id();
        auto& parts=s.templates[id];
        for(auto len=r.count(128);len;--len) {
            require_field(++total<=262144);
            parts.push_back(r.part(actions));
        }
        require_field(!parts.empty());
    }
    for(auto n=r.count();n;--n) {
        auto id=new_id();
        auto& e=s.applied[id];
        e.target=r.u();e.group=r.u();e.part=r.part(actions);
        e.duration=r.i();e.remaining=r.d();e.interval=r.d();e.phase=r.d();
        e.limit=r.i();e.pool=r.i();e.mask=r.i();e.vulnerable=r.i();e.hp=r.i();e.force=r.i();
        for(auto& penalty:e.penalty)penalty=static_cast<int>(r.count(255));
        require_field(e.target && e.group && e.group<s.next && e.duration>=0 && e.duration<=2 &&
                      e.hp>=0 && e.hp<=10000 && e.force>=0 && e.force<=10000 &&
                      e.limit>=0 && e.limit<=1000000 && e.pool>=-1 && e.pool<=1000000 &&
                      (e.interval==0 || e.interval>=.049) && s.actors[e.target].size()<1024);
        if(e.part.type==31)require_field(e.part.number()>=0 && e.part.number()<6);
        s.actors[e.target].push_back(id);
    }
    for(auto n=r.count();n;--n) {
        auto target=r.u();
        require_field(!s.cursors.count(target));
        auto& queue=s.cursors[target];
        for(auto len=r.count(1024);len;--len) {
            auto id=r.u();
            require_field(!s.applied.count(id) || s.applied.at(id).target==target);
            queue.push_back(id);
        }
    }
    for(auto n=r.count();n;--n) {
        auto id=new_id();
        Talent t{r.i(),r.i(),r.i(),r.i()};
        require_field(t.type>=0 && t.type<=2 && t.id>=0 && t.id<=65535);
        s.talents[id]=t;
        require_field(s.by_talent.emplace(std::make_pair(t.type,t.id),id).second);
    }
    for(auto map:{&s.spell_events,&s.last_cast,&s.last_hit,&s.contexts}) {
        for(auto n=r.count();n;--n) {
            auto id=r.u();require_field(map->emplace(id,r.power()).second);
        }
    }
    for(auto map:{&s.failure,&s.last_feat}) {
        for(auto n=r.count();n;--n) {
            auto id=r.u();require_field(map->emplace(id,r.i()).second);
        }
    }
    require_field(r.pos==payload.size());
    state_=std::move(temp);
}
} // namespace k1
