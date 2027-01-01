// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "ncs.hpp"

namespace k1 {
class Campaign;
struct Planet {
    int id=-1;
    std::string name,description,icon,model,tag;
    bool selectable=false;
};
class GalaxyMap {
public:
    bool begin(Campaign&,const ncs::Call&);
    bool active() const {return open_;}
    // The menu excludes the current and locked planets. Use the same ID
    // as choose() so a preview always matches the highlighted destination.
    const Planet* preview(std::size_t index) const {
        if(!open_||index>=choices_.size()||choices_[index]<0)return nullptr;
        for(const auto& planet:planets)if(planet.id==choices_[index])return &planet;
        return nullptr;
    }
    bool choose(Campaign&,std::size_t index);
    void cancel(Campaign&);
    std::string title,text;
    std::vector<std::string> options;
    std::vector<Planet> planets;
    int current=-1,destination=-1;
private:
    bool open_=false;
    std::vector<int> choices_;
    void refresh(const Campaign&);
};
} // namespace k1
