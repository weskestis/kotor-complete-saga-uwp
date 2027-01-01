// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "chargen.hpp"
#include <map>

namespace k1 {
class Campaign;
struct Entity;
struct DialogNode;
namespace ncs {struct Call;}

struct JournalItem {
    std::string tag,title,text;
    bool complete=false;
    int stage=0,priority=0,planet=-1,xp=0;
};
struct PowerChoice {
    int id=-1;
    std::string name,description,icon;
    int priority=-1;
};
struct LevelChoice {
    // Omitted values use the recommendations in the PC rule tables.
    int ability=-1;
    std::vector<int> skills, feats, powers;
    bool auto_skills=true;
};
struct LevelOptions {
    Character hero;
    int ability=-1,feat_count=0,power_count=0;
    std::vector<FeatChoice> feats;
    std::vector<PowerChoice> powers;
};

class Advancement {
public:
    explicit Advancement(const Resources&);
    int next_xp(const Entity&) const;
    int kill_xp(const Entity& player,const Entity& foe) const;
    int plot_xp(std::string name,int percentage=100) const;
    int quest_xp(std::string category,int stage=-1) const;
    void recruit(Campaign&,Entity&) const;
    void grant_xp(Campaign&,int amount) const;
    void grant_dialog_xp(Campaign&,const DialogNode&) const;
    std::vector<JournalItem> journal(const Campaign&) const;
    LevelOptions options(const Campaign&,const Entity&,int class_id=-1,const LevelChoice& picks={}) const;
    bool level_up(Campaign&,Entity&,int class_id=-1,const LevelChoice& picks={}) const;
    bool grant_jedi(Campaign&,Entity&,int class_id) const;
private:
    const Resources& db_;
    FeatRules feats_;
    TwoDA xp_,kills_,classes_,powers_,spells_;
    std::map<std::string,int> plots_,quest_rewards_;
    std::vector<int> plot_rewards_;
    std::map<std::string,int> quest_plots_;
    std::map<std::string,std::map<int,JournalItem>> quests_;
    std::vector<PowerChoice> available(const Entity&,int class_id) const;
    bool advance(const Campaign&,Entity&,int class_id,const LevelChoice&,LevelOptions* options) const;
};

class LevelScreen {
public:
    bool begin(Campaign&,std::uint32_t actor);
    bool begin(Campaign&,const ncs::Call&);
    bool choose(Campaign&,std::size_t index);
    void cancel(Campaign&);
    bool active() const {return actor_!=0;}
    std::string title,text;
    std::vector<std::string> options;
    bool committed=false;
private:
    enum class Page { Summary,Ability,Skill,Feat,Power,FeatDetail,PowerDetail,Confirm };
    enum class Action { Auto,Ability,Skill,Feat,Power,Raise,Train,Refund,Recommend,
                        Preview,Confirm,Accept,Back,Undo,Apply };
    struct Button {Action action;int value;};
    std::vector<Button> buttons_;
    std::uint32_t actor_=0;
    int level_=0,preview_=-1;
    Page page_=Page::Summary;
    LevelChoice picks_;
    void refresh(Campaign&);
    void close();
};
} // namespace k1
