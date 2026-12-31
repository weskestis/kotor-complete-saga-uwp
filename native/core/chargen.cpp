// SPDX-License-Identifier: GPL-3.0-or-later
// PC GOG reconstruction 0819/0820, 0822, 0825. See NOTICE-reconstruction.txt.
#include "chargen.hpp"
#include "campaign.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace k1 {
namespace {
int wrap(int index,int step,std::size_t count) {
    if(!count)return -1;
    const auto n=static_cast<int>(count);
    return static_cast<int>(((static_cast<std::int64_t>(index)+step)%n+n)%n);
}
std::string lower(std::string text) {
    for(char& c:text)if(c>='A' && c<='Z')c=static_cast<char>(c+'a'-'A');
    return text;
}
bool knows(const std::vector<int>& known,int feat) {
    return std::find(known.begin(),known.end(),feat)!=known.end();
}
int point_cost(int before) {
    if(before<8 || before>=18)return 0;
    return before<14?1:before<16?2:3;
}
int rank(int p) {return p>0?p:65536;}

// 00711390. The first three characters all use start distributions. Later
// steps use a sliding pair and separate internal / terminal distributions.
// Bound retries when an installed table has no valid path.
class Letters {
    static constexpr int n=28, blocks=1+n+n*n;
    static constexpr char alphabet[]="abcdefghijklmnopqrstuvwxyz'-";
    std::vector<float> table;
    std::mt19937& random;
    int draw(int block,int part) {
        const float chance=static_cast<float>(random()&32767u)*(1.f/32767.f);
        const auto base=(block*3+part)*n;
        for(int i=0;i<n;++i)if(chance<table[base+i])return i;
        return -1;
    }
public:
    Letters(const Resources& db,const std::string& ref,std::mt19937& rng):random(rng) {
        auto data=db.read(ref,2036);
        if(data.size()!=9+blocks*3*n*sizeof(float) || std::memcmp(data.data(),"LTR V1.0",8) || data[8]!=n)
            throw std::runtime_error("Unsupported PC name table "+ref);
        table.resize(blocks*3*n);
        std::memcpy(table.data(),data.data()+9,table.size()*sizeof(float));
        for(float x:table)if(!std::isfinite(x) || x<0 || x>1.001f)
            throw std::runtime_error("Invalid letter chance in "+ref);
    }
    std::string make(int limit) {
        std::array<int,16> sequence{};
        int size=0, failures=0;
        for(int tries=0;tries<384 && failures<5;++tries) {
            const int block=!size?0:size==1?1+sequence[0]:1+n+n*sequence[size-2]+sequence[size-1];
            if(size<3) {
                int c=draw(block,0);
                if(c<0)size=0;
                else sequence[size++]=c;
                continue;
            }
            const bool end=static_cast<int>(random()%12)<=size || size>=limit-1;
            int c=draw(block,end?2:1);
            if(c<0) {
                if(!end && size>3)--size;
                else {++failures;size=0;}
                continue;
            }
            sequence[size++]=c;
            if(end) {
                std::string result;
                for(int i=0;i<size;++i)result+=alphabet[sequence[i]];
                if(result[0]>='a' && result[0]<='z')result[0]=static_cast<char>(result[0]-'a'+'A');
                return result;
            }
        }
        return {};
    }
};
} // namespace

FeatRules::FeatRules(const Resources& db):db_(db),classes_(db.table("classes")),feats_(db.table("feat")) {}

std::vector<FeatChoice> FeatRules::choices(const Rules& rules,const Character& hero,
                                           const std::vector<int>& known,FeatGain remaining) const {
    std::vector<FeatChoice> result;
    if(!hero.count || !(remaining.regular || remaining.bonus))return result;
    auto prefix=classes_.get(hero.classes.at(hero.count-1).profession,"featstable");
    if(!feats_.has(prefix+"_list"))return result;
    const int level=hero.level(), attack=hero.bonuses(rules).attack;
    int caster_level=0;
    for(unsigned j=0;j<hero.count;++j)
        if(classes_.integer(hero.classes[j].profession,"spellcaster",0))
            caster_level=std::max(caster_level,int(hero.classes[j].level));
    // 0064A2E0 / 0064A4C0. A feat that satisfies both columns may occupy
    // either kind of slot. Automatically granted feats consume neither.
    for(std::size_t i=0;i<feats_.rows();++i) {
        int type=feats_.integer(i,prefix+"_list");
        bool regular=type==0 || type==1,bonus=type==1 || type==2;
        if(!(regular && remaining.regular) && !(bonus && remaining.bonus))continue;
        if(knows(known,static_cast<int>(i)) || feats_.integer(i,prefix+"_granted")>level)continue;
        if(feats_.integer(i,"mincharlevel")>level || feats_.integer(i,"minattackbonus")>attack ||
           feats_.integer(i,"minstr")>hero.base[Str] || feats_.integer(i,"mindex")>hero.base[Dex] ||
           feats_.integer(i,"minint")>hero.base[Int] || feats_.integer(i,"minwis")>hero.base[Wis] ||
           feats_.integer(i,"minspelllvl")>caster_level)continue;
        const auto skill=feats_.integer(i,"reqskill");
        if(skill>=0 && !hero.usable(rules,skill))continue;
        bool blocked=false,any=false,met=false;
        for(auto k:{"prereqfeat1","prereqfeat2"}) {
            const int needed=feats_.integer(i,k);
            if(needed>=0 && !knows(known,needed))blocked=true;
        }
        for(int j=0;j<5;++j) {
            const int needed=feats_.integer(i,"orreqfeat"+std::to_string(j));
            if(needed<0)continue;
            any=true;
            met|=knows(known,needed);
        }
        if(blocked || (any && !met))continue;
        auto label=db_.text(feats_.integer(i,"name"));
        if(label.empty())continue;
        result.push_back({static_cast<int>(i),std::move(label),db_.text(feats_.integer(i,"description")),
                          lower(feats_.get(i,"icon")),feats_.integer(i,prefix+"_recom"),regular,bonus});
    }
    return result;
}

Chargen::Chargen(const Resources& db,const Rules& rules,std::size_t selection)
    :db_(db),rules_(rules),feat_rules_(db),portraits_(db.table("portraits")),
     rng_(static_cast<std::uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count())) {
    if(db_.has("namefilter",2017)) {
        auto table=db_.table("namefilter");
        for(std::size_t i=0;i<table.rows();++i)filter_.push_back(lower(table.get(i,"name")));
    }
    choose(selection);
}
void Chargen::choose(std::size_t selection) {
    auto origin=rules_.choices.at(selection);
    const bool different=rules_.choices.at(choice).gender!=origin.gender;
    choice=selection;
    alignment=50;
    faces_.clear();
    for(std::size_t i=0;i<portraits_.rows();++i)
        if(portraits_.integer(i,"forpc")==1 && portraits_.integer(i,"sex")==origin.gender)
            faces_.push_back(static_cast<int>(i));
    if(faces_.empty())throw std::runtime_error("Missing player portraits");
    if(different || name.empty()) {
        face=static_cast<int>(rng_()%faces_.size());
        random_name();
    }
    Entity actor;
    actor.classes.push_back({origin.profession,1,{}});
    grant_class_feats(db_,actor);
    granted=std::move(actor.feats);
    recommend();
}
void Chargen::refresh(bool keep) {
    int previous=-1;
    if(keep && selected_feat>=0 && static_cast<std::size_t>(selected_feat)<feats.size())
        previous=feats[selected_feat].id;
    feats=feat_rules_.choices(rules_,hero,granted,hero.feat_gain(rules_));
    selected_feat=-1;
    for(std::size_t i=0;i<feats.size();++i) {
        if(feats[i].id==previous) {selected_feat=static_cast<int>(i);return;}
        if(selected_feat<0 || rank(feats[i].priority)<rank(feats[selected_feat].priority))
            selected_feat=static_cast<int>(i);
    }
}
void Chargen::reset() {
    hero=new_character(rules_,rules_.choices.at(choice).profession,{{8,8,8,8,8,8}});
    refresh(false);
}
void Chargen::recommend() {
    const auto cls=rules_.choices.at(choice).profession;
    hero=new_character(rules_,cls,rules_.classes.at(cls).recommended);
    hero.recommend(rules_,cls,true);
    refresh(false);
}
int Chargen::cost(std::size_t ability) const {
    return ability<hero.base.size()?point_cost(hero.base[ability]):0;
}
int Chargen::points() const {
    int left=30;
    for(auto score:hero.base) {
        if(score<8 || score>18)return -1;
        for(int p=8;p<score;++p)left-=point_cost(p);
    }
    return left;
}
bool Chargen::adjust(std::size_t ability,int delta) {
    if(ability>=hero.base.size() || (delta!=1 && delta!=-1))return false;
    const int value=hero.base[ability]+delta;
    if(value<8 || value>18 || (delta>0 && points()<cost(ability)))return false;
    auto scores=hero.base;
    scores[ability]=static_cast<Byte>(value);
    auto updated=new_character(rules_,rules_.choices.at(choice).profession,scores);
    // When INT falls keep purchased ranks in slot order up to the new budget.
    for(std::size_t i=0;i<hero.ranks.size();++i)
        for(int j=0;j<hero.ranks[i];++j)if(!updated.increase(rules_,i))break;
    hero=std::move(updated);
    refresh(true);
    return true;
}
void Chargen::cycle_face(int delta) {face=wrap(face,delta,faces_.size());}
void Chargen::cycle_feat(int delta) {selected_feat=wrap(selected_feat,delta,feats.size());}
int Chargen::portrait() const {return faces_.at(wrap(face,0,faces_.size()));}
int Chargen::appearance() const {
    int cls=rules_.choices.at(choice).profession;
    return portraits_.integer(portrait(),cls==0?"appearance_l":cls==2?"appearance_s":"appearancenumber");
}
std::string Chargen::portrait_ref() const {
    return lower(portraits_.get(portrait(),alignment<10?"baseresrefvvve":alignment<20?"baseresrefvve":
                              alignment<30?"baseresrefve":alignment<40?"baseresrefe":"baseresref"));
}
bool Chargen::valid_name(const std::string& text) const {
    // 006FA102: eighteen characters in the original name edit control.
    if(text.empty() || text.size()>18 || text.front()==' ' || text.back()==' ')return false;
    auto s=lower(text);
    bool letter=false;
    for(char c:s) {
        if(c>='a' && c<='z')letter=true;
        else if(c!=' ' && c!='-' && c!='\'')return false;
    }
    return letter;
}
bool Chargen::set_name(std::string value) {
    if(!valid_name(value))return false;
    name=std::move(value);
    return true;
}
void Chargen::random_name() {
    // 006F9BF0 / 007118C0. The original picker requests 15 total letters
    // across the human given name and surname, with a variable split.
    Letters first(db_,rules_.choices.at(choice).gender?"humanf":"humanm",rng_);
    Letters last(db_,"humanl",rng_);
    auto accepted=[this](const std::string& s) {
        return !s.empty() && std::find(filter_.begin(),filter_.end(),lower(s))==filter_.end();
    };
    for(int attempt=0;attempt<8;++attempt)
        for(int split=5+static_cast<int>(rng_()%5);split<10;++split) {
            auto a=first.make(split),b=last.make(15-split);
            if(accepted(a) && accepted(b) && set_name(a+" "+b))return;
        }
    if(name.empty())throw std::runtime_error("Cannot generate a human name");
}
bool Chargen::ready() const {
    if(choice>=rules_.choices.size() || hero.count!=1 || hero.level()!=1 ||
       hero.classes[0].profession!=rules_.choices[choice].profession ||
       hero.base!=hero.current || points()!=0 || alignment<0 || alignment>100 ||
       !valid_name(name) || appearance()<0 || selected_feat<0 ||
       static_cast<std::size_t>(selected_feat)>=feats.size() || hero.ranks.size()!=rules_.skills.size())
        return false;
    int budget=new_character(rules_,hero.classes[0].profession,hero.base).points;
    for(std::size_t i=0;i<hero.ranks.size();++i) {
        if(hero.ranks[i]>hero.skill_cap(rules_,i))return false;
        budget-=hero.ranks[i]*hero.skill_cost(rules_,i);
    }
    return budget==hero.points;
}
void Chargen::apply(Entity& pc) const {
    if(!ready())throw std::logic_error("Character creation is incomplete");
    const auto start=rules_.choices.at(choice);
    pc.name=name;
    pc.gender=start.gender;
    pc.sound_set=start.sound;
    pc.race=hero.race;
    pc.appearance=appearance();
    pc.alignment=alignment;
    pc.portrait=portrait();
    pc.classes={{start.profession,1,{}}};
    std::copy(hero.current.begin(),hero.current.end(),pc.abilities.begin());
    std::copy_n(hero.ranks.begin(),std::min(pc.skills.size(),hero.ranks.size()),pc.skills.begin());
    pc.skill_points=hero.points;
    pc.feats=granted;
    pc.feats.push_back(feats.at(selected_feat).id);
    pc.base_hp=rules_.classes.at(start.profession).hit_die;
    pc.hp=pc.max_hp=std::max(1,pc.base_hp+hero.modifier(Con)+int(knows(pc.feats,84)));
}
} // namespace k1
