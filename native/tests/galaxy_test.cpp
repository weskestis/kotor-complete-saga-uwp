// SPDX-License-Identifier: GPL-3.0-or-later
#include "galaxy.hpp"
#include "campaign.hpp"
#include "control.hpp"
#include <cmath>
#include <algorithm>
#include <stdexcept>

namespace {
void check(bool ok) {
    if(!ok)throw std::runtime_error("PC galaxy map mismatch");
}
void test_boarding(const std::filesystem::path& root) {
    using namespace k1;
    if(!std::filesystem::exists(root/"modules"/"korr_m33aa.rim"))return;
    auto s=load_session(root);
    s.game=std::make_unique<Campaign>(s.database,load_module(root,"korr_m33aa",s.database.get()),
                                      s.hero,s.rules.choices.at(s.choice),"Tester",93);
    auto& g=*s.game;
    g.code="korr_m33aa";
    g.story.numbers["k_current_planet"]=30;
    g.story.numbers["k_future_planet"]=30;
    g.story.numbers["k_kotor_master"]=30;
    g.story.numbers["k_star_map"]=50;
    g.story.visited.insert("ebo_m12aa");
    Control pad(s);
    g.interface_command=[&](const ncs::Call& c){return pad.handle(c);};
    g.transition={"ebo_m12aa","K_EBN_RAMP_ENTRANCE",{}};
    Buttons reverse;reverse.forward=-1.f;
    for(int n=0;n<40;++n)pad.step(reverse,.05f);
    auto ramp=g.get(g.find("K_EBN_RAMP_ENTRANCE"));
    const auto& p=g.get(g.leader)->pose;
    if(!ramp||g.code!="ebo_m12aa"||pad.panel!=Panel::Play||
       std::hypot(ramp->pose.x-p.x,ramp->pose.y-p.y)>.05f)
        throw std::runtime_error("Held stick walked back onto the boarding ramp");
    pad.step({},.05f);
    for(int n=0;n<10&&pad.panel==Panel::Play;++n)pad.step(reverse,.05f);
    if(pad.panel!=Panel::Roster)throw std::runtime_error("Ramp exit failed after stick release");
}
}
void test_galaxy_pc(const std::filesystem::path& root) {
    using namespace k1;
    if(!std::filesystem::exists(root/"modules"/"ebo_m12aa.rim"))return;
    test_boarding(root);
    auto db=std::make_shared<Resources>(root);
    auto rules=load_rules(*db);
    auto origin=rules.choices[2];
    auto actor=new_character(rules,origin.profession,rules.classes[origin.profession].recommended);
    Campaign g(db,load_module(root,"ebo_m12aa",db.get()),actor,origin,"Test",93);
    g.code="ebo_m12aa";
    GalaxyMap map;
    g.interface_command=[&](const ncs::Call& call){return map.begin(g,call);};
    auto find=[&](int ref) {
        auto it=std::find(map.options.begin(),map.options.end(),db->text(ref));
        return static_cast<std::size_t>(it-map.options.begin());
    };
    auto terminal=g.find("GalaxyMap");
    check(terminal && g.get(terminal)->on_used=="k_pebn_galaxy");
    g.story.numbers["k_current_planet"]=15;
    g.story.numbers["k_kotor_master"]=15;
    g.interact(terminal);
    check(map.active() && map.current==3 && map.destination==-1 && map.planets.size()>=5);
    check(find(32211)==map.options.size() && find(32218)==map.options.size());
    auto tatooine=find(32216);
    check(tatooine<map.options.size() && map.choose(g,tatooine));
    check(map.destination==4 && !map.text.empty() && g.transition.module.empty());
    map.cancel(g);
    check(map.active() && g.selected_planet==-1 && map.destination==-1);
    map.cancel(g);
    check(!map.active() && !g.story.numbers.count("k_future_planet"));
    g.interact(terminal);
    check(map.choose(g,find(32216)));
    g.planet_selectable[4]=false;
    check(!map.choose(g,0) && g.transition.module.empty() && find(32216)==map.options.size());
    map.cancel(g);
    g.interact(terminal);
    check(map.choose(g,find(32216)));
    const auto before=g.scripts_run;
    check(map.choose(g,0) && !map.active() && g.selected_planet==4 && g.scripts_run>before);
    check(g.story.numbers.at("k_future_planet")==35 && g.story.numbers.at("k_kalo_bandon")==10);
    check(g.transition.module=="stunt_12" && !g.transition.movies.empty() && g.faults.empty());
}
