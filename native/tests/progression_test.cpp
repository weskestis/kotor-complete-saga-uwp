#include "campaign.hpp"
#include "progression.hpp"
#include <algorithm>
#include <stdexcept>

namespace {
void check(bool ok) {
    if(!ok)throw std::runtime_error("PC advancement mismatch");
}
}
void test_progression_pc(const std::filesystem::path& root) {
    using namespace k1;
    auto db=std::make_shared<Resources>(root);
    if(!db->has("global",2056) || !db->has("humanm",2036))return;
    auto rules=load_rules(*db);
    Advancement progress(*db);
    auto m=load_module(root,"end_m01aa",db.get());
    Chargen menu(*db,rules);
    Campaign g(db,m,menu.hero,rules.choices[menu.choice],menu.name,menu.appearance());
    auto& pc=*g.get(Campaign::player);
    menu.apply(pc);
    g.add_quest("END_ATTACK",1);
    auto journal=progress.journal(g);
    check(journal.size()==1 && !journal[0].complete && journal[0].stage==1);
    check(!journal[0].title.empty() && !journal[0].text.empty() && !journal[0].xp);
    g.add_quest("end_attack",99);
    check(progress.journal(g).at(0).complete);
    check(progress.quest_xp("tat18ac_dragonhunt")==500);
    check(progress.quest_xp("tat18ac_dragonhunt",60)==100);
    check(progress.quest_xp("tat18ac_dragonhunt",70)==400);
    check(progress.quest_xp("not_in_journal")==0 && progress.plot_xp("TAT_KOMAD",80)==400);
    g.add_quest("tat18ac_dragonhunt",60);
    journal=progress.journal(g);
    check(journal.size()==2 && journal[0].stage==60 && journal[1].complete);
    Entity enemy;
    enemy.challenge=2;
    check(progress.kill_xp(pc,enemy)==200);
    pc.xp=999;
    check(progress.next_xp(pc)==1000 && !progress.level_up(g,pc));
    progress.grant_xp(g,1);
    check(pc.xp==1000);
    auto first=progress.options(g,pc);
    check(first.hero.level()==2 && !first.feats.empty() && first.power_count==0);
    LevelChoice picks;
    picks.feats={999};
    check(!progress.level_up(g,pc,-1,picks) && pc.level()==1);
    picks.feats={first.feats.front().id};
    picks.auto_skills=false;
    check(progress.level_up(g,pc,-1,picks));
    check(pc.skill_points>0 && pc.level()==2 && pc.feats.back()==picks.feats.front());
    check(!progress.level_up(g,pc) && progress.next_xp(pc)==3000);
    check(!progress.grant_jedi(g,pc,2));
    auto saved=pc;
    for(int cls:{3,4,5}) {
        pc=saved;
        auto jedi=progress.options(g,pc,cls);
        check(jedi.hero.level()==3 && jedi.power_count==2 && !jedi.powers.empty());
        check(progress.grant_jedi(g,pc,cls) && !progress.grant_jedi(g,pc,cls));
        check(pc.classes.back().powers.size()==2 && pc.max_force>=40 && pc.level()==3 && pc.xp==3000);
        check(std::find(pc.feats.begin(),pc.feats.end(),116)!=pc.feats.end());
        int score=pc.abilities[Wis];
        LevelChoice chosen;
        chosen.ability=Wis;
        pc.xp=190000;
        check(progress.level_up(g,pc,-1,chosen) && pc.abilities[Wis]==score+1);
        while(pc.level()<20) {
            auto level=pc.level();
            auto hp=pc.hp;
            check(progress.level_up(g,pc) && pc.level()==level+1 && pc.hp>hp);
        }
        check(progress.next_xp(pc)==-1 && !progress.level_up(g,pc));
        check(pc.classes.back().powers.size()>=19);
    }
}
