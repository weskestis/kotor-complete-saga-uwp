#include "chargen.hpp"
#include "campaign.hpp"
#include "appearance.hpp"
#include <algorithm>
#include <set>
#include <stdexcept>

namespace {
void check(bool ok) {
    if(!ok)throw std::runtime_error("PC character generation mismatch");
}
}
void test_chargen_pc(const std::filesystem::path& root) {
    using namespace k1;
    auto db=std::make_shared<Resources>(root);
    if(!db->has("humanm",2036))return;
    auto rules=load_rules(*db);
    Appearance looks(*db);
    Chargen menu(*db,rules);
    check(menu.ready() && menu.choice==2 && menu.alignment==50);
    check(!menu.set_name("") && !menu.set_name(" ") && !menu.set_name("a\nb") &&
          !menu.set_name("1234567890123456789"));
    check(menu.set_name("A'na Vale"));
    for(std::size_t index=0;index<rules.choices.size();++index) {
        auto origin=rules.choices[index];
        menu.choose(index);
        check(menu.ready() && menu.points()==0);
        check(menu.hero.base==rules.classes[origin.profession].recommended);
        const int recommended[]={30,8,113};
        check(menu.feats.at(menu.selected_feat).id==recommended[origin.profession]);
        std::set<int> portraits;
        int original=menu.face;
        for(int i=0;i<15;++i) {
            check(menu.appearance()==looks.player(origin.profession,origin.gender,menu.face));
            check(portraits.insert(menu.portrait()).second && !menu.portrait_ref().empty());
            menu.cycle_face(-1);
            menu.random_name();
            check(menu.name.find(' ')!=std::string::npos && menu.name.size()<=16 && menu.ready());
        }
        check(menu.face==original);
        std::set<int> offered;
        for(const auto& f:menu.feats) {
            check(!f.name.empty() && !f.description.empty());
            check(std::find(menu.granted.begin(),menu.granted.end(),f.id)==menu.granted.end());
            check(offered.insert(f.id).second);
            menu.selected_feat=static_cast<int>(&f-menu.feats.data());
            Entity pc;
            menu.apply(pc);
            check(pc.alignment==50 && pc.name==menu.name && pc.gender==origin.gender);
            check(pc.sound_set==origin.sound && pc.appearance==menu.appearance());
            check(pc.skill_points==menu.hero.points && pc.feats.size()==menu.granted.size()+1);
            check(pc.feats.back()==f.id && pc.max_hp==pc.base_hp+menu.hero.modifier(Con)+(f.id==84));
        }
        check(offered.count(84) && !offered.count(123));
        if(origin.profession==2)check(!offered.count(4) && !offered.count(35));
        menu.cycle_feat(1);
        check(menu.selected_feat==0);
        menu.reset();
        check(menu.points()==30 && !menu.ready());
        check(!menu.adjust(Str,-1) && !menu.adjust(6,1) && !menu.adjust(Str,2));
        for(int ability:{Str,Dex}) {
            for(int i=8;i<18;++i) {
                check(menu.cost(ability)==(i<14?1:i<16?2:3));
                if(ability==Dex && i==17)break;
                check(menu.adjust(ability,1));
            }
        }
        check(menu.points()==1 && !menu.adjust(Dex,1) && !menu.adjust(Str,1));
        check(menu.adjust(Con,1) && menu.ready() && !menu.adjust(Wis,1));
        menu.alignment=101;
        check(!menu.ready());
        menu.alignment=50;
        menu.reset();
        int budget=menu.hero.points;
        for(int n=0;n<10;++n)check(menu.adjust(Int,1));
        check(menu.hero.points>budget);
        menu.hero.recommend(rules,origin.profession,true);
        for(int n=0;n<10;++n)check(menu.adjust(Int,-1));
        int used=0;
        for(std::size_t i=0;i<menu.hero.ranks.size();++i)
            used+=menu.hero.ranks[i]*menu.hero.skill_cost(rules,i);
        check(menu.hero.points+used==budget);
        menu.recommend();
        check(menu.ready());
    }
}
