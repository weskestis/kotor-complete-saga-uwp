// SPDX-License-Identifier: GPL-3.0-or-later
#include "progression.hpp"
#include "archive.hpp"
#include "campaign.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <set>

namespace k1 {
namespace {
using archive::lower;
std::string localized(const Resources& db,const archive::Gff& g,archive::U32 row,const char* key) {
    std::string local;
    auto ref=g.localized(key,row,false,&local);
    return ref==archive::absent?local:db.text(ref);
}
bool knows(const std::vector<int>& known,int id) {
    return std::find(known.begin(),known.end(),id)!=known.end();
}
template<class T>
int pick(const std::vector<T>& offered,int desired) {
    int best=-1,priority=65536;
    for(const auto& choice:offered) {
        if(desired>=0) {
            if(choice.id==desired)return desired;
        } else if(best<0 || (choice.priority>0 && choice.priority<priority)) {
            best=choice.id;
            if(choice.priority>0)priority=choice.priority;
        }
    }
    return best;
}
bool prerequisites(const std::string& list,const std::set<int>& known) {
    if(list.empty() || list=="****")return true;
    auto ptr=list.data(),end=ptr+list.size();
    do {
        int value=-1;
        auto parse=std::from_chars(ptr,end,value);
        if(parse.ec!=std::errc{} || !known.count(value))return false;
        if(parse.ptr==end)return true;
        if(*parse.ptr!='_')return false;
        ptr=parse.ptr+1;
    } while(ptr<end);
    return false;
}
int mod(int score) {return ability_mod(static_cast<Byte>(std::clamp(score,0,255)));}
int vitality(const Entity& e,int n) {
    const int bonus=mod(e.abilities[Con])+(knows(e.feats,124)?2:int(knows(e.feats,84)))+
                    (knows(e.feats,95)?2:0);
    return n*bonus;
}
int force(const Entity& e) {
    int n=0;
    for(const auto& c:e.classes)if(c.id>=3 && c.id<=5)n+=c.level;
    return n*(mod(e.abilities[Wis])+mod(e.abilities[Cha]))+(knows(e.feats,116)?40:0);
}
bool permitted_skill(const Entity& actor,const Rules& rules,std::size_t id) {
    if(id>=rules.skills.size())return false;
    auto& row=rules.skills[id];
    return (actor.id==Campaign::player || row.npc) && (actor.race!=5 || row.droid);
}
}

Advancement::Advancement(const Resources& db)
    :db_(db),feats_(db),xp_(db.table("exptable")),kills_(db.table("xptable")),
     classes_(db.table("classes")),powers_(db.table("classpowergain")),spells_(db.table("spells")) {
    auto plot=db.table("plot");
    for(std::size_t i=0;i<plot.rows();++i){
        plot_rewards_.push_back(plot.integer(i,"xp",0));
        plots_[lower(plot.get(i,"label"))]=plot_rewards_.back();
    }
    if(!db.has("global",2056))return;
    auto bytes=db.read("global",2056);
    archive::Gff g(archive::view(bytes),"JRL V3.2");
    for(auto category:g.list("Categories",true)) {
        JournalItem entry;
        entry.tag=lower(g.text(category,"Tag"));
        entry.priority=g.integer(category,"Priority");
        entry.planet=g.integer(category,"PlanetID",-1);
        entry.title=localized(db,g,category,"Name");
        const auto row=g.integer(category,"PlotIndex",-1);
        quest_plots_[entry.tag]=row;
        int xp=row>=0 && static_cast<std::size_t>(row)<plot.rows()?plot.integer(row,"xp",0):0;
        quest_rewards_[entry.tag]=xp;
        for(auto stage:g.list("EntryList",true,category)) {
            entry.stage=g.integer(stage,"ID");
            entry.text=localized(db,g,stage,"Text");
            entry.complete=g.integer(stage,"End")!=0;
            // XP_Percentage is a fraction. Some authored values exceed one.
            double reward=double(g.number(stage,"XP_Percentage"))*xp;
            entry.xp=static_cast<int>(std::round(std::clamp(reward,0.0,2147483647.0)));
            quests_[entry.tag][entry.stage]=entry;
        }
    }
}
int Advancement::next_xp(const Entity& e) const {
    const auto level=e.level();
    if(level<=0 || level>=20 || static_cast<std::size_t>(level)>=xp_.rows())return -1;
    return xp_.integer(level,"xp");
}
int Advancement::kill_xp(const Entity& player,const Entity& foe) const {
    if(foe.kind!=ObjectKind::Creature || !std::isfinite(foe.challenge) || foe.challenge<=0)return 0;
    auto level=player.level();
    if(level<1 || static_cast<std::size_t>(level)>kills_.rows())return 0;
    auto cr=static_cast<int>(std::min(20.f,foe.challenge));
    return kills_.integer(level-1,"c"+std::to_string(cr),0);
}
int Advancement::plot_xp(std::string name,int percentage) const {
    auto it=plots_.find(lower(name));
    if(it==plots_.end())return 0;
    return static_cast<int>(std::clamp(std::int64_t(it->second)*percentage/100,
                                       std::int64_t(0),std::int64_t(2147483647)));
}
int Advancement::quest_xp(std::string category,int stage) const {
    auto tag=lower(category);
    if(stage<0) {
        auto row=quest_rewards_.find(tag);
        return row==quest_rewards_.end()?0:row->second;
    }
    auto row=quests_.find(tag);
    if(row==quests_.end())return 0;
    auto entry=row->second.find(stage);
    return entry==row->second.end()?0:entry->second.xp;
}
void Advancement::recruit(Campaign& game,Entity& actor) const {
    // UTC files specify class levels but no corresponding XP. Preserve any
    // scripted XP and place new recruits on the party's shared XP track.
    auto player=game.get(Campaign::player);
    int level=actor.level();
    if(!player || player==&actor || actor.kind!=ObjectKind::Creature || actor.removed ||
       level<1 || level>20 || static_cast<std::size_t>(level)>xp_.rows())return;
    actor.xp=std::max({actor.xp,xp_.integer(level-1,"xp",0),player->xp});
}
void Advancement::grant_xp(Campaign& game,int amount) const {
    if(amount<=0)return;
    std::set<Id> recipients(game.story.party.begin(),game.story.party.end());
    // The player still earns shared XP during the Leviathan rescue, when
    // a companion temporarily replaces them in the active party.
    recipients.insert(Campaign::player);
    for(const auto& member:game.story.available)recipients.insert(member.second);
    for(Id id:recipients)if(auto e=game.get(id);e && e->kind==ObjectKind::Creature) {
        e->xp=static_cast<int>(std::min<std::int64_t>(2147483647,std::int64_t(e->xp)+amount));
    }
}
void Advancement::grant_dialog_xp(Campaign& game,const DialogNode& node) const {
    if(node.plot_index<0 || static_cast<std::size_t>(node.plot_index)>=plot_rewards_.size() ||
       !std::isfinite(node.plot_xp) || node.plot_xp<=0)return;
    // PC 1.03 0059f3c0 and 005666e0 round up twice. Keep the original
    // float inputs and wide intermediates. A stored 0.1f becomes 11%,
    // and some authored awards intentionally exceed 100%.
    const double percent=std::ceil(double(node.plot_xp)*100.);
    const double xp=std::ceil(plot_rewards_[node.plot_index]*percent*double(.01f));
    const int amount=static_cast<int>(std::clamp(xp,0.,2147483647.));
    if(!amount)return;
    std::string reward;
    if(!node.quest.empty()){
        // Alternate branches often advance the same journal stage. The
        // journal can also pay a distinct plot reward (e.g. Bolook).
        auto quest=lower(node.quest);
        auto it=quest_plots_.find(quest);
        if(it!=quest_plots_.end() && it->second==node.plot_index &&
           quest_xp(quest,node.quest_entry)>0)return;
        reward="q:"+quest+":"+std::to_string(node.quest_entry)+":"+std::to_string(node.plot_index);
    } else {
        // A shared conversation can be run by different speakers. Persist
        // authored identities so a respawn cannot reset the same reward.
        const auto& d=game.talk;
        const auto* owner=game.get(d.owner);
        const auto& c=d.cursor;
        reward="d:"+lower(game.code)+":"+lower(d.data.resref)+":"+
               (owner?lower(owner->tag.empty()?owner->resref:owner->tag):std::string{})+
               (c.answering()?":r":":e")+std::to_string(c.answering()?c.answer:c.entry);
    }
    if(game.story.dialog_rewards.insert(std::move(reward)).second)grant_xp(game,amount);
}
std::vector<JournalItem> Advancement::journal(const Campaign& game) const {
    std::vector<JournalItem> rows;
    for(auto& [tag,stage]:game.story.quests) {
        auto q=quests_.find(lower(tag));
        if(q==quests_.end())continue;
        auto pos=q->second.find(stage);
        if(pos==q->second.end())continue;
        auto item=pos->second;
        item.title=game.expand(item.title);
        item.text=game.expand(item.text);
        rows.push_back(std::move(item));
    }
    std::sort(rows.begin(),rows.end(),[](const JournalItem& a,const JournalItem& b){
        if(a.complete!=b.complete)return !a.complete;
        if(a.priority!=b.priority)return a.priority<b.priority;
        return a.title<b.title;
    });
    return rows;
}

std::vector<PowerChoice> Advancement::available(const Entity& e,int cls) const {
    if(cls<3 || cls>5)return {};
    const char* col=cls==3?"guardian":cls==4?"consular":"sentinel";
    const char* priority=e.alignment<50?"dark_recom":"light_recom";
    std::set<int> known(e.special_powers.begin(),e.special_powers.end());
    for(auto& c:e.classes)known.insert(c.powers.begin(),c.powers.end());
    std::vector<PowerChoice> result;
    for(std::size_t i=0;i<spells_.rows();++i) {
        int id=static_cast<int>(i);
        // Only the protagonist may select either tier of Force Persuade.
        // Existing NPC powers from the template are still preserved.
        if(e.id!=Campaign::player && (id==6 || id==14))continue;
        if(spells_.integer(i,"usertype")!=1 || known.count(id) ||
           spells_.integer(i,col,255)>e.level() || !prerequisites(spells_.get(i,"prerequisites"),known))continue;
        result.push_back({id,db_.text(spells_.integer(i,"name")),db_.text(spells_.integer(i,"spelldesc")),
                          lower(spells_.get(i,"iconresref")),spells_.integer(i,priority)});
    }
    return result;
}

bool Advancement::advance(const Campaign& game,Entity& e,int cls,const LevelChoice& chosen,LevelOptions* options) const {
    const auto& rules=game.rules;
    const int old=e.level();
    if(e.kind!=ObjectKind::Creature || e.classes.empty() || e.classes.size()>2 || old<=0 || old>=20 ||
       e.removed || e.dying || e.skill_points<0 || e.skill_points>65000)return false;
    if(cls<0)cls=e.classes.back().id;
    if(cls<0 || static_cast<std::size_t>(cls)>=rules.classes.size())return false;
    // A new class is introduced by the script-driven Jedi training event.
    auto advancing=std::find_if(e.classes.begin(),e.classes.end(),[&](const SpawnClass& c){return c.id==cls;});
    if(advancing==e.classes.end()) {
        if(e.classes.size()!=1 || e.classes.front().id>2 || cls<3 || cls>5)return false;
        e.classes.push_back({cls,0,{}});
        advancing=std::prev(e.classes.end());
    }
    const int old_hp=vitality(e,old),old_force=force(e);
    Character hero;
    hero.points=static_cast<std::uint16_t>(e.skill_points);
    hero.race=static_cast<std::uint16_t>(e.race);
    for(auto& c:e.classes) {
        if(c.id<0 || static_cast<std::size_t>(c.id)>=rules.classes.size() || c.level<0 || c.level>20)return false;
        hero.classes[hero.count++]={static_cast<Byte>(c.id),static_cast<Byte>(c.level)};
    }
    int ability=-1;
    if((old+1)%4==0) {
        ability=chosen.ability;
        if(ability<0) {
            const auto& primary=classes_.get(cls,"primaryabil");
            for(std::size_t i=0;i<ability_keys.size();++i)
                if(primary==ability_keys[i])ability=static_cast<int>(i);
        }
        if(ability<0 || ability>=6 || e.abilities[ability]>=255)return false;
        ++e.abilities[ability];
    } else if(chosen.ability>=0)return false;
    for(std::size_t i=0;i<hero.base.size();++i)
        hero.base[i]=hero.current[i]=static_cast<Byte>(std::clamp(e.abilities[i],0,255));
    hero.ranks.resize(rules.skills.size());
    for(std::size_t i=0;i<e.skills.size() && i<hero.ranks.size();++i)
        hero.ranks[i]=static_cast<Byte>(std::clamp(e.skills[i],0,255));
    hero.advance(rules,cls);
    ++advancing->level;
    for(int skill:chosen.skills)
        if(skill<0 || !permitted_skill(e,rules,skill) || !hero.increase(rules,skill))return false;
    if(chosen.auto_skills && !options)hero.recommend(rules,cls,e.id==Campaign::player);
    e.skill_points=hero.points;
    std::copy_n(hero.ranks.begin(),std::min(e.skills.size(),hero.ranks.size()),e.skills.begin());

    const bool had_sensitive=knows(e.feats,116);
    grant_class_feats(db_,e);
    if(e.id!=Campaign::player && !had_sensitive)
        e.feats.erase(std::remove(e.feats.begin(),e.feats.end(),116),e.feats.end());
    auto gains=hero.feat_gain(rules);
    int count=gains.regular+gains.bonus;
    auto prefix=classes_.get(cls,"spellgaintable");
    int spells=powers_.has(prefix)?powers_.integer(advancing->level-1,prefix,0):0;
    if(count>16 || spells<0 || spells>16 || chosen.feats.size()>static_cast<std::size_t>(count) ||
       chosen.powers.size()>static_cast<std::size_t>(spells))return false;
    if(options) {
        options->hero=hero;
        options->ability=ability;
        options->feat_count=count-static_cast<int>(chosen.feats.size());
        options->power_count=spells-static_cast<int>(chosen.powers.size());
    }
    for(int j=0;j<count;++j) {
        auto offered=feats_.choices(rules,hero,e.feats,gains);
        bool manual=static_cast<std::size_t>(j)<chosen.feats.size();
        if(options && !manual) {options->feats=std::move(offered);break;}
        int next=pick(offered,manual?chosen.feats[j]:-1);
        if(next<0) {
            if(manual)return false;
            break;
        }
        for(auto& f:offered)if(f.id==next) {
            if(f.bonus && gains.bonus)--gains.bonus;
            else if(gains.regular)--gains.regular;
        }
        e.feats.push_back(next);
    }
    for(int j=0;j<spells;++j) {
        auto offered=available(e,cls);
        bool manual=static_cast<std::size_t>(j)<chosen.powers.size();
        if(options && !manual) {options->powers=std::move(offered);break;}
        int next=pick(offered,manual?chosen.powers[j]:-1);
        if(next<0) {
            if(manual)return false;
            break;
        }
        advancing->powers.push_back(next);
    }
    int hp=rules.classes[cls].hit_die;
    e.base_hp+=hp;
    e.hp=e.max_hp=std::max(1,e.max_hp+hp+vitality(e,old+1)-old_hp);
    e.force=e.max_force=std::max(0,e.max_force+classes_.integer(cls,"forcedie",0)+force(e)-old_force);
    return true;
}

LevelOptions Advancement::options(const Campaign& game,const Entity& e,int cls,const LevelChoice& picks) const {
    auto trial=e;
    LevelOptions result;
    if(!advance(game,trial,cls,picks,&result))return {};
    return result;
}
bool Advancement::level_up(Campaign& game,Entity& e,int cls,const LevelChoice& picks) const {
    const int required=next_xp(e);
    if(required<0 || e.xp<required || (cls>=0 && std::none_of(e.classes.begin(),e.classes.end(),
        [cls](const SpawnClass& c){return c.id==cls;})))return false;
    auto trial=e;
    if(!advance(game,trial,cls,picks,nullptr))return false;
    e=std::move(trial);
    game.run(game.module.on_player_level,Campaign::module_id,{e.id});
    return true;
}
bool Advancement::grant_jedi(Campaign& game,Entity& e,int cls) const {
    if(e.classes.size()!=1 || e.classes[0].id>2 || cls<3 || cls>5 ||
       e.kind!=ObjectKind::Creature || e.dying || e.removed ||
       static_cast<std::size_t>(cls)>=game.rules.classes.size())return false;
    const int required=next_xp(e);
    if(required<0)return false;
    // AddMultiClass is followed by a separate ShowLevelUpGUI action. Leave
    // the first level pending so the player can choose the initial powers.
    e.classes.push_back({cls,0,{}});
    e.xp=std::max(e.xp,required);
    return true;
}
} // namespace k1

namespace k1 {
bool LevelScreen::begin(Campaign& game,const ncs::Call& call) {
    return call.name=="ShowLevelUpGUI" && begin(game,game.main_pc());
}
bool LevelScreen::begin(Campaign& game,std::uint32_t actor) {
    if(active())return false;
    committed=false;
    auto e=game.get(actor);
    if(!e || !game.party_member(actor) || e->dying)return false;
    auto threshold=game.growth.next_xp(*e);
    if(threshold<0 || e->xp<threshold)return false;
    actor_=actor;
    level_=e->level();
    picks_={};
    picks_.auto_skills=false;
    page_=Page::Summary;
    refresh(game);
    return active();
}
void LevelScreen::close() {
    actor_=0;
    options.clear();
    buttons_.clear();
}
void LevelScreen::cancel(Campaign& game) {
    if(!active())return;
    switch(page_) {
    case Page::Summary:close();return;
    case Page::FeatDetail:page_=Page::Feat;break;
    case Page::PowerDetail:page_=Page::Power;break;
    default:page_=Page::Summary;break;
    }
    refresh(game);
}
void LevelScreen::refresh(Campaign& game) {
    const auto* actor=game.get(actor_);
    if(!actor || actor->level()!=level_) {close();return;}
    auto plan=game.growth.options(game,*actor,-1,picks_);
    if(!plan.hero.count) {close();return;}
    auto label=[&](int id){return game.db->text(id);};
    auto push=[&](std::string s,Action action,int value=-1) {
        options.push_back(std::move(s));
        buttons_.push_back({action,value});
    };
    auto& hero=plan.hero;
    auto& rules=game.rules;
    const auto cls=hero.classes[hero.count-1];
    options.clear();
    buttons_.clear();
    title=label(1071)+"   /   "+actor->name;
    text=rules.classes.at(cls.profession).name+"   "+std::to_string(cls.level);
    switch(page_) {
    case Page::Summary: {
        text+="\n";
        for(std::size_t i=0;i<hero.base.size();++i)
            text+=std::string(ability_keys[i])+" "+std::to_string(hero.base[i])+"   ";
        bool needs_feat=plan.feat_count && !plan.feats.empty();
        bool needs_power=plan.power_count && !plan.powers.empty();
        if(plan.ability>=0)
            push(label(209)+"   "+ability_names[plan.ability]+" +1",Action::Ability);
        push(label(233)+"   "+std::to_string(hero.points),Action::Skill);
        if(needs_feat || !picks_.feats.empty())
            push(label(232)+"   "+std::to_string(plan.feat_count),Action::Feat);
        if(needs_power || !picks_.powers.empty())
            push(label(755)+"   "+std::to_string(plan.power_count),Action::Power);
        if(!needs_feat && !needs_power)push(label(1073),Action::Confirm);
        push(label(36812),Action::Auto);
        break;
    }
    case Page::Ability:
        title=label(209);
        for(int i=0;i<6;++i)push(std::string(ability_names[i])+"   "+std::to_string(actor->abilities[i])+
                          "  +1"+(i==plan.ability?"  *":""),Action::Raise,i);
        break;
    case Page::Skill:
        title=label(233)+"   "+std::to_string(hero.points);
        text.clear();
        for(std::size_t i=0;i<hero.ranks.size();++i) {
            int id=static_cast<int>(i),cost=hero.skill_cost(rules,i);
            if(!cost || !permitted_skill(*actor,rules,i))continue;
            std::string row=rules.skills[i].name+"   "+std::to_string(hero.ranks[i])+
                           "/"+std::to_string(hero.skill_cap(rules,i));
            if(cost<=hero.points && hero.ranks[i]<hero.skill_cap(rules,i))
                push("+  "+row+"  ("+std::to_string(cost)+")",Action::Train,id);
            if(knows(picks_.skills,id))push("-  "+row,Action::Refund,id);
        }
        if(hero.points)push(label(221),Action::Recommend);
        if(!picks_.skills.empty())push(label(38456),Action::Undo);
        break;
    case Page::Feat:
        title=label(232);
        for(auto& v:plan.feats)push(v.name,Action::Preview,v.id);
        if(!picks_.feats.empty())push(label(38456),Action::Undo);
        break;
    case Page::Power:
        title=label(755);
        for(auto& v:plan.powers)push(v.name,Action::Preview,v.id);
        if(!picks_.powers.empty())push(label(38456),Action::Undo);
        break;
    case Page::FeatDetail:case Page::PowerDetail: {
        auto detail=[&](const auto& rows) {
            for(auto& v:rows)if(v.id==preview_) {
                title=v.name;
                text=v.description;
                push(label(1073),Action::Accept,v.id);
            }
        };
        if(page_==Page::FeatDetail)detail(plan.feats);
        else detail(plan.powers);
        break;
    }
    case Page::Confirm:
        title=label(1071);
        if(plan.ability>=0)text+="\n"+std::string(ability_names[plan.ability])+" +1";
        for(std::size_t i=0;i<hero.ranks.size() && i<actor->skills.size();++i) {
            int added=hero.ranks[i]-actor->skills[i];
            if(added>0)text+="\n"+rules.skills[i].name+" +"+std::to_string(added);
        }
        if(!picks_.feats.empty()) {
            auto tab=game.db->table("feat");
            for(int id:picks_.feats)text+="\n"+label(tab.integer(id,"name"));
        }
        if(!picks_.powers.empty()) {
            auto tab=game.db->table("spells");
            for(int id:picks_.powers)text+="\n"+label(tab.integer(id,"name"));
        }
        push(label(1073),Action::Apply);
        break;
    }
    push(label(page_==Page::Summary?1581:219),Action::Back);
}
bool LevelScreen::choose(Campaign& game,std::size_t index) {
    if(!active() || index>=buttons_.size())return false;
    auto actor=game.get(actor_);
    if(!actor || actor->level()!=level_ || !game.party_member(actor_)) {close();return false;}
    auto [action,value]=buttons_[index];
    switch(action) {
    case Action::Back:cancel(game);return true;
    case Action::Auto:case Action::Apply: {
        auto selected=action==Action::Auto?LevelChoice{}:picks_;
        if(!game.growth.level_up(game,*actor,-1,selected))return false;
        committed=true;
        close();
        return true;
    }
    case Action::Ability:page_=Page::Ability;break;
    case Action::Skill:page_=Page::Skill;break;
    case Action::Feat:page_=Page::Feat;break;
    case Action::Power:page_=Page::Power;break;
    case Action::Confirm:page_=Page::Confirm;break;
    case Action::Raise: {
        // A changed prerequisite may invalidate already selected skills or
        // feats. Preserve all valid choices and drop only the invalid tail.
        picks_.ability=value;
        while(!game.growth.options(game,*actor,-1,picks_).hero.count) {
            if(!picks_.skills.empty())picks_.skills.pop_back();
            else if(!picks_.feats.empty())picks_.feats.pop_back();
            else if(!picks_.powers.empty())picks_.powers.pop_back();
            else return false;
        }
        page_=Page::Summary;
        break;
    }
    case Action::Train:picks_.skills.push_back(value);break;
    case Action::Refund: {
        auto it=std::find(picks_.skills.begin(),picks_.skills.end(),value);
        if(it==picks_.skills.end())return false;
        picks_.skills.erase(it);
        break;
    }
    case Action::Recommend: {
        auto plan=game.growth.options(game,*actor,-1,picks_);
        auto trained=plan.hero;
        trained.recommend(game.rules,actor->classes.back().id,actor_==Campaign::player);
        for(std::size_t i=0;i<trained.ranks.size();++i)
            for(int j=plan.hero.ranks[i];j<trained.ranks[i];++j)
                picks_.skills.push_back(static_cast<int>(i));
        break;
    }
    case Action::Undo:
        if(page_==Page::Skill)picks_.skills.clear();
        if(page_==Page::Feat && !picks_.feats.empty())picks_.feats.pop_back();
        if(page_==Page::Power && !picks_.powers.empty())picks_.powers.pop_back();
        break;
    case Action::Preview:
        preview_=value;
        page_=page_==Page::Feat?Page::FeatDetail:Page::PowerDetail;
        break;
    case Action::Accept:
        if(page_==Page::FeatDetail)picks_.feats.push_back(value);
        else picks_.powers.push_back(value);
        page_=Page::Summary;
        break;
    }
    refresh(game);
    return true;
}
} // namespace k1
