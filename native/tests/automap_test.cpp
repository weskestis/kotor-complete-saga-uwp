// SPDX-License-Identifier: GPL-3.0-or-later
#include "automap.hpp"
#include "campaign.hpp"
#include "texture.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace {
void check(bool ok) {
    if(!ok)throw std::runtime_error("PC automap calibration mismatch");
}
}
void test_automap_pc(const std::filesystem::path& root) {
    using namespace k1;
    auto db=std::make_shared<Resources>(root);
    TextureSource gui(*db,true);
    if(!gui.has("lbl_mapm01aa"))return;
    auto rules=load_rules(*db);
    auto start=rules.choices[2];
    auto hero=new_character(rules,start.profession,rules.classes[start.profession].recommended);
    int modules=0,active=0,notes=0,nodes=0,aligned=0;
    for(auto& path:std::filesystem::directory_iterator(root/"modules")) {
        auto name=path.path().stem().string(),ext=path.path().extension().string();
        if((ext!=".rim" && ext!=".RIM") || (name.size()>=2 &&
           (name.substr(name.size()-2)=="_s" || name.substr(name.size()-2)=="_S")))continue;
        auto m=load_module(root,name,db.get());
        ++modules;
        if(!m.map.resolution)continue;
        ++active;
        Campaign g(db,std::move(m),hero,start,"Map",93);
        g.code=name;
        const auto& map=g.module.map;
        float x=0,y=0;
        check(Automap::project(g.module,map.wx1,map.wy1,x,y));
        check(std::abs(x-map.mx1)<.0001f && std::abs(y-map.my1)<.0001f);
        check(Automap::project(g.module,map.wx2,map.wy2,x,y));
        check(std::abs(x-map.mx2)<.0001f && std::abs(y-map.my2)<.0001f);
        auto& pc=g.entities.at(Campaign::player);
        if(name=="end_m01aa") {
            pc.pose={map.wx1,map.wy1,0,0,1,0};
            check(!g.automap.discovered(g,pc.pose.x,pc.pose.y));
            g.automap.explore(g);
            check(g.automap.discovered(g,pc.pose.x,pc.pose.y));
            check(!g.automap.discovered(g,map.wx2,map.wy2));
            auto old=g.automap.frame(g,gui).revision;
            g.automap.explore(g);
            check(old && old==g.automap.frame(g,gui).revision);
            auto& mini=g.automap.frame(g,gui,true);
            check(mini.height==mini.width && mini.width>0);
            auto it=std::find_if(mini.markers.begin(),mini.markers.end(),[](auto& p){return p.leader;});
            check(it!=mini.markers.end() && it->dx>.99f && std::abs(it->dy)<.01f &&
                  std::abs(it->x-.5f)<.01f && std::abs(it->y-.5f)<.01f);
            g.automap.reveal(g,map.wx2,map.wy2,0);
            check(g.automap.discovered(g,map.wx2,map.wy2) && old!=g.automap.frame(g,gui).revision);
        }
        g.automap.reveal(g,0,0,-1);
        const auto& frame=g.automap.frame(g,gui);
        check(frame.width==440 && frame.height==256 && frame.pixels.size()==440*256*4);
        for(auto& mark:frame.markers) {
            if(mark.party)continue;
            check(!mark.text.empty() && g.get(mark.id)->has_map_note && g.get(mark.id)->map_note_enabled);
            ++notes;
        }
        // Compare projected PC path nodes to the actual map image. A 512-wide
        // fit incorrectly includes the right-hand padding of the atlas.
        for(auto& pt:g.module.path_points) {
            ++nodes;
            if(!Automap::project(g.module,pt.x,pt.y,x,y) || x<0 || x>=1 || y<0 || y>=1)continue;
            auto index=4u*(static_cast<unsigned>(y*frame.height)*frame.width+static_cast<unsigned>(x*frame.width));
            if(std::max({frame.pixels[index],frame.pixels[index+1],frame.pixels[index+2]})>50)++aligned;
        }
    }
    if(modules==117)check(active==91 && notes>=295 && nodes>1000 && aligned*100>nodes*94);
}
