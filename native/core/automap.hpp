// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <map>
#include <cstdint>
#include <string>
#include <vector>

namespace k1 {
class Campaign;
class TextureSource;
struct Module;
struct MapMarker {
    float x=0,y=0,dx=0,dy=0;
    std::uint32_t id=0;
    std::string text;
    bool party=false,leader=false;
};
struct MapFrame {
    unsigned width=0,height=0;
    std::vector<std::uint8_t> pixels; // top-down premultiplied BGRA
    std::vector<MapMarker> markers;  // normalized x/y and unit direction
    std::uint64_t revision=0;        // bitmap only, markers update independently
};
class Automap {
    friend struct CampaignArchive;
public:
    void explore(const Campaign&);
    void reveal(const Campaign&,float world_x,float world_y,int radius=-1);
    bool discovered(const Campaign&,float world_x,float world_y) const;
    static bool project(const Module&,float world_x,float world_y,float& x,float& y);
    const MapFrame& frame(const Campaign&,TextureSource& gui,bool minimap=false);
private:
    std::map<std::string,std::vector<std::uint8_t>> fog_;
    std::string loaded_;
    std::vector<std::uint8_t> base_;
    MapFrame full_,mini_;
    std::uint64_t dirty_=0,shown_=0;
    int cx_=0,cy_=0;
};
} // namespace k1
