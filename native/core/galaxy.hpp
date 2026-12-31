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
