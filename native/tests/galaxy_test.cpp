// SPDX-License-Identifier: GPL-3.0-or-later
#include "galaxy.hpp"
#include "campaign.hpp"
#include <algorithm>
#include <stdexcept>

namespace {
void check(bool ok) {
    if(!ok)throw std::runtime_error("PC galaxy map mismatch");
}
}
void test_galaxy_pc(const std::filesystem::path& root) {
    using namespace k1;
    if(!std::filesystem::exists(root/"modules"/"ebo_m12aa.rim"))return;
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
    auto check_previews=[&]{
        check(!map.options.empty());
        for(std::size_t i=0;i+1<map.options.size();++i){
            auto planet=map.preview(i);
            check(planet && planet->selectable && planet->id!=map.current && planet->name==map.options[i]);
        }
        check(!map.preview(map.options.size()-1) && !map.preview(map.options.size()));
    };
    check_previews();
    auto tatooine=find(32216);
    check(map.preview(tatooine) && map.preview(tatooine)->id==4);
    check(tatooine<map.options.size() && map.choose(g,tatooine));
    check(map.destination==4 && !map.text.empty() && g.transition.module.empty());
    check(map.preview(0) && map.preview(0)->id==4 && !map.preview(1));
    map.cancel(g);
    check(map.active() && g.selected_planet==-1 && map.destination==-1);
    map.cancel(g);
    check(!map.active() && !map.preview(0) && !g.story.numbers.count("k_future_planet"));
    g.interact(terminal);
    check(map.choose(g,find(32216)));
    g.planet_selectable[4]=false;
    check(!map.choose(g,0) && g.transition.module.empty() && find(32216)==map.options.size());
    check_previews();
    map.cancel(g);
    g.interact(terminal);
    check(map.choose(g,find(32216)));
    const auto before=g.scripts_run;
    check(map.choose(g,0) && !map.active() && g.selected_planet==4 && g.scripts_run>before);
    check(g.story.numbers.at("k_future_planet")==35 && g.story.numbers.at("k_kalo_bandon")==10);
    check(g.transition.module=="stunt_12" && !g.transition.movies.empty() && g.faults.empty());
}
