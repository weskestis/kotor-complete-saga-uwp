// Compare the typed port to reconstructed function bodies, outside the game.
// Reference pointer fields are indexes into this fixture's pointer table so
// a 64-bit test machine doesn't overwrite adjacent fields at x86 offsets.
#include "catalog.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iostream>
#include <random>
#include <stdexcept>
#include <type_traits>
namespace ref {
using Word=std::uint32_t;
using U8=std::uint8_t;
constexpr double kHalf_0073f3d0=.5;
constexpr std::uint16_t kWord_0074bf10=5;
void* kotor_cell_rules_007a3a28;
std::array<U8*,32> pointers;
void* addr(std::uintptr_t a) { return reinterpret_cast<void*>(a); }
template <typename T> T ld(const void* p, std::uintptr_t pos) {
    const auto* q=static_cast<const U8*>(p)+pos;
    if constexpr (std::is_pointer_v<T> || std::is_same_v<T,std::uintptr_t>) {
        Word handle;
        std::memcpy(&handle,q,4);
        return reinterpret_cast<T>(pointers.at(handle));
    } else {
        T v;
        std::memcpy(&v,q,sizeof v);
        return v;
    }
}
template <typename T> void st(void* p, std::uintptr_t pos,T v) {
    std::memcpy(static_cast<U8*>(p)+pos,&v,sizeof v);
}
#include "reference.inc"

int checks=0;
void same(bool ok,const char* operation) {
    ++checks;
    if(!ok) throw std::runtime_error(std::string("Divergence in ")+operation+" at "+std::to_string(checks));
}
struct Fixture {
    U8 game[256]{}, hero[384]{}, ranks[255]{}, adjusted[255]{};
    std::vector<U8> prof,skills,entries;
    explicit Fixture(const k1::Rules& r) :
      prof(0x1a0*r.classes.size()),skills(32*r.skills.size()),entries(12*r.skills.size()*r.classes.size()){
        kotor_cell_rules_007a3a28=game;
        pointers={nullptr,prof.data(),skills.data(),ranks,adjusted};
        st<Word>(game,0xac,1);st<Word>(game,0xb4,2);
        game[0xab]=static_cast<U8>(r.skills.size());
        for(std::size_t i=0;i<r.skills.size();++i){
            auto& s=r.skills[i];
            st<Word>(skills.data(),32*i+0x18,s.ability);
            st<Word>(skills.data(),32*i+0x1c,s.untrained*2+s.all_classes*8+s.npc*16+s.droid*32);
        }
        for(std::size_t i=0;i<r.classes.size();++i) {
            auto& c=r.classes[i];
            auto q=prof.data()+i*0x1a0;
            q[0x56]=c.skill_base;
            for(unsigned j=0;j<60;++j) {
                auto p=c.progression[j];
                q[0x18+j]=p.attack; q[0x57+j]=p.fortitude;
                q[0x93+j]=p.will; q[0xcf+j]=p.reflex;
            }
            for(unsigned j=0;j<20;++j) {
                q[0x150+j]=c.feats[j].regular;
                q[0x13c+j]=c.feats[j].bonus;
            }
            auto a=entries.data()+i*12*r.skills.size();
            pointers.at(5+i)=a;
            st<Word>(q,0x164,static_cast<Word>(5+i));
            unsigned short m=0;
            for(unsigned short j=0;j<c.skills.size();++j) {
                auto& s=c.skills[j];
                if (!s.eligible) continue;
                st(a,12*m,j);
                st<Word>(a,12*m+4,s.preferred);
                st<int>(a,12*m+8,s.priority);
                ++m;
            }
            st(q,0x168,m);
        }
    }
    void compare(const k1::Rules& r,k1::Character c,std::mt19937& rng) {
        std::memset(hero,0xa5,sizeof hero);
        std::fill_n(ranks,255,0);
        st<Word>(hero,0x84,4);st<Word>(hero,0x88,3);
        st<std::uint16_t>(hero,0xae,0);st(hero,0x24,c.race);
        hero[0x40]=c.dex_adjust;
        std::copy(c.base.begin(),c.base.end(),hero+0x3a);
        std::copy(c.current.begin(),c.current.end(),hero+0x34);
        unsigned levels=1+rng()%20;
        const unsigned transition=1+rng()%levels;
        const auto first=rng()%r.classes.size();
        for(unsigned lv=1; lv<=levels; ++lv) {
            const auto id=(first+(lv>transition))%r.classes.size();
            c.advance(r,id);
            hero[0x32]=c.count;
            for(unsigned j=0;j<c.count;++j) {
                hero[0xf0+j*32]=c.classes[j].profession;
                hero[0xf1+j*32]=c.classes[j].level;
            }
            kotor_m15b_levelup_stats_add_skill_points_per_level_00648a00(hero,nullptr);
            same(c.points==skill_points(hero),"level pool");
            const auto b=c.bonuses(r);
            kotor_m15b_levelup_stats_set_fort_saving_throw_00648b30(hero,nullptr);
            kotor_m15b_levelup_stats_set_will_saving_throw_00648be0(hero,nullptr);
            kotor_m15b_levelup_stats_set_reflex_saving_throw_00648c90(hero,nullptr);
            same(b.fortitude==hero[0x5c]&&b.will==hero[0x5d]&&b.reflex==hero[0x5e],"saves");
            same(b.attack==kotor_m15b_levelup_stats_get_base_attack_bonus_006479f0(hero,nullptr),"attack");
            same(c.attacks(r)==kotor_m15b_creature_stats_calculate_num_attacks_00647ae0(hero,nullptr),"attacks");
            U8 n=0,m=0;
            kotor_m15b_levelup_stats_calc_number_feats_00648fe0(hero,nullptr,&n,&m);
            same(c.feat_gain(r).regular==n && c.feat_gain(r).bonus==m,"feat slots");
        }
        kotor_m15b_creature_stats_update_ability_modified_skill_ranks_00649380(hero,nullptr);
        for(int j=0;j<16;++j) {
            const auto i=static_cast<std::uint16_t>(rng()%r.skills.size());
            same(c.skill_cost(r,i)==kotor_m15b_levelup_stats_get_skill_point_cost_00647900(hero,nullptr,i,1),"cost");
            if(rng()%3) {
                const auto inc=kotor_m15b_levelup_stats_increase_skill_rank_00648d50(hero,nullptr,i);
                same(c.increase(r,i)==bool(inc),"buy");
            } else {
                kotor_m15b_levelup_stats_decrease_skill_rank_00648eb0(hero,nullptr,i,0);
                c.decrease(r,i);
            }
            same(c.points==skill_points(hero)&&c.ranks[i]==ranks[i],"balance");
            same(c.usable(r,i)==bool(kotor_m15b_creature_stats_get_can_use_skill_006477e0(hero,nullptr,i)),"usable");
            same(c.skill_value(r,i)==k1::as_signed(adjusted[i]),"derived rank");
        }
        const bool ignore=(rng()&1)!=0;
        const auto cls=c.classes[c.count-1].profession;
        c.recommend(r,cls,ignore);
        kotor_m15b_levelup_stats_add_default_package_skills_006491a0(hero,nullptr,cls,ignore);
        same(c.points==skill_points(hero)&&std::equal(c.ranks.begin(),c.ranks.end(),ranks),"recommendations");
    }
};
} // namespace ref

int main(int argc,char** argv) {
    if(argc!=2) return 2;
    const k1::Resources db(argv[1]);
    const auto r=k1::load_rules(db);
    ref::Fixture fixture(r);
    std::mt19937 rng(10103);
    for(int i=0;i<256;++i)
        ref::same(k1::ability_mod(i)==ref::kotor_m15b_creature_stats_ability_mod_00647630(nullptr,nullptr,i),"modifier");
    for(int i=0;i<10000;++i) {
        k1::Character c;
        for(auto& n:c.base)n=static_cast<k1::Byte>(8+rng()%25);
        c.current=c.base; c.dex_adjust=static_cast<k1::Byte>(rng()%4);
        c.race=static_cast<std::uint16_t>(5+rng()%2);
        c.ranks.resize(r.skills.size());
        fixture.compare(r,c,rng);
    }
    std::cout<<"10,000 state sequences, "<<ref::checks<<" checks passed against reconstruction.\n";
}
