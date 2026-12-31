// SPDX-License-Identifier: GPL-3.0-or-later
#include "galaxy.hpp"
#include "campaign.hpp"
#include "archive.hpp"

namespace k1 {
namespace {
bool enabled(const std::map<int,bool>& table,int id) {
    auto it=table.find(id);
    return it!=table.end() && it->second;
}
bool can_travel(const Campaign& game,int id) {
    return enabled(game.planet_available,id) && enabled(game.planet_selectable,id);
}
}
bool GalaxyMap::begin(Campaign& game,const ncs::Call& call) {
    if(active() || call.name!="ShowGalaxyMap" || call.args.empty())return false;
    // The placeable's OnUsed script determines the visible and unlocked
    // planets. The numeric globals use a different encoding from 2DA IDs.
    current=call.args[0].i;
    destination=-1;
    const auto table=game.db->table("planetary");
    planets.clear();
    for(std::size_t i=0;i<table.rows();++i) {
        int id=static_cast<int>(i);
        if(!enabled(game.planet_available,id))continue;
        auto name=game.db->text(table.integer(i,"name"));
        if(name.empty())continue;
        planets.push_back({id,name,game.expand(game.db->text(table.integer(i,"description"))),
                           archive::lower(table.get(i,"icon")),archive::lower(table.get(i,"model")),
                           table.get(i,"guitag"),can_travel(game,id)});
    }
    open_=true;
    game.selected_planet=-1;
    refresh(game);
    return true;
}
void GalaxyMap::refresh(const Campaign& game) {
    title=game.db->text(33571);
    text.clear();
    choices_.clear();
    options.clear();
    for(auto& p:planets) {
        p.selectable=can_travel(game,p.id);
        if(destination>=0) {
            if(p.id!=destination)continue;
            title=p.name;
            text=p.description;
            if(p.selectable && destination!=current) {
                options.push_back(game.db->text(48582)+"   "+p.name);
                choices_.push_back(p.id);
            }
        } else if(p.id==current) {
            title+="   /   "+p.name;
            text=p.description;
        } else if(p.selectable) {
            options.push_back(p.name);
            choices_.push_back(p.id);
        }
    }
    options.push_back(game.db->text(1581));
    choices_.push_back(-1);
}
void GalaxyMap::cancel(Campaign& game) {
    if(!open_)return;
    game.selected_planet=-1;
    if(destination>=0) {
        destination=-1;
        refresh(game);
        return;
    }
    open_=false;
    choices_.clear();
    options.clear();
}
bool GalaxyMap::choose(Campaign& game,std::size_t index) {
    if(!open_ || index>=choices_.size())return false;
    auto id=choices_[index];
    if(id==-1) {cancel(game);return true;}
    if(id==current || !can_travel(game,id)) {
        destination=-1;
        refresh(game);
        return false;
    }
    if(destination<0) {
        destination=id;
        refresh(game);
        return true;
    }
    if(destination!=id || !game.module.has("k_sup_galaxymap",2010,game.db.get()))return false;
    game.selected_planet=id;
    open_=false;
    options.clear();
    choices_.clear();
    // This is the script referenced by the PC executable. It checks plot
    // state, selects any intervening scenes and queues the transition.
    game.run("k_sup_galaxymap",Campaign::player,{Campaign::player});
    return true;
}
} // namespace k1
