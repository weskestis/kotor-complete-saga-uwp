// SPDX-License-Identifier: GPL-3.0-or-later
#include "automap.hpp"
#include "campaign.hpp"
#include "picture.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>

namespace k1 {
namespace {
// map.gui / LBL_Map uses 440 by 256 active pixels. The GUI archive stores
// those rows padded on the right to a power-of-two texture width of 512.
constexpr int width=440,height=256;
using Cells=std::vector<std::uint8_t>;
std::uint64_t revision() {
    static std::atomic<std::uint64_t> serial{0};
    return ++serial;
}
struct Grid {
    int cols,rows;
    explicit Grid(const AreaMap& map)
        :cols(std::clamp(map.resolution,0,256)),rows((cols*height+width-1)/width) {}
    std::size_t size() const {return static_cast<std::size_t>(cols*rows);}
    bool visible(const Cells& cells,float x,float y) const {
        if(!cols || cells.size()!=size() || !(x>=0 && x<=1 && y>=0 && y<=1))return false;
        int col=std::min(static_cast<int>(x*cols),cols-1);
        int row=std::min(static_cast<int>(y*rows),rows-1);
        return cells[row*cols+col]!=0;
    }
};
bool slope(const AreaMap& m,float& dx,float& dy) {
    if(m.resolution<=0 || m.resolution>256 || m.axis<0 || m.axis>3)return false;
    const auto x=m.wx2-m.wx1,y=m.wy2-m.wy1;
    if(std::abs(x)<1e-5f || std::abs(y)<1e-5f)return false;
    dx=(m.mx2-m.mx1)/(m.axis>=2?y:x);
    dy=(m.my2-m.my1)/(m.axis>=2?x:y);
    return std::isfinite(dx) && std::isfinite(dy) && dx!=0 && dy!=0;
}
std::string area_id(const Campaign& g) {return g.code.empty()?g.module.area:g.code;}
}
bool Automap::project(const Module& module,float wx,float wy,float& x,float& y) {
    const auto& m=module.map;
    float dx,dy;
    if(!slope(m,dx,dy))return false;
    // ARE NorthAxis 2/3 exchange the two world axes. The anchor pairs
    // already encode direction, including the downward screen Y axis.
    x=m.mx1+dx*(m.axis>=2?wy-m.wy1:wx-m.wx1);
    y=m.my1+dy*(m.axis>=2?wx-m.wx1:wy-m.wy1);
    return std::isfinite(x) && std::isfinite(y);
}
bool Automap::discovered(const Campaign& game,float wx,float wy) const {
    auto it=fog_.find(area_id(game));
    float x,y;
    return it!=fog_.end() && project(game.module,wx,wy,x,y) && Grid(game.module.map).visible(it->second,x,y);
}
void Automap::explore(const Campaign& game) {
    for(auto id:game.story.party) {
        auto e=game.get(id);
        if(!e || !e->active || e->dying)continue;
        reveal(game,e->pose.x,e->pose.y,6);
    }
}
void Automap::reveal(const Campaign& game,float wx,float wy,int radius) {
    float dx,dy;
    const auto& map=game.module.map;
    if(!slope(map,dx,dy))return;
    Grid grid(map);
    auto& cells=fog_[area_id(game)];
    if(cells.size()!=grid.size())cells.assign(grid.size(),0);
    bool changed=false;
    auto uncover=[&](std::size_t i) {
        if(!cells[i]) {cells[i]=1;changed=true;}
    };
    if(radius<0) {
        for(std::size_t i=0;i<cells.size();++i)uncover(i);
    } else {
        float x,y;
        if(!project(game.module,wx,wy,x,y))return;
        // Compare the world-space circle to each candidate cell rectangle,
        // so a point near an edge also uncovers the adjacent visible cell.
        const float distance=static_cast<float>(radius);
        float lx=(x-std::abs(dx)*distance)*grid.cols,hx=(x+std::abs(dx)*distance)*grid.cols;
        float ly=(y-std::abs(dy)*distance)*grid.rows,hy=(y+std::abs(dy)*distance)*grid.rows;
        if(lx>grid.cols || hx<0 || ly>grid.rows || hy<0)return;
        const float sx=1.f/grid.cols,sy=1.f/grid.rows;
        int left=static_cast<int>(std::clamp(lx,0.f,float(grid.cols-1)));
        int right=static_cast<int>(std::clamp(hx,0.f,float(grid.cols-1)));
        int top=static_cast<int>(std::clamp(ly,0.f,float(grid.rows-1)));
        int bottom=static_cast<int>(std::clamp(hy,0.f,float(grid.rows-1)));
        for(int row=top;row<=bottom;++row)for(int col=left;col<=right;++col) {
            auto u=(x-std::clamp(x,col*sx,(col+1)*sx))/dx;
            auto v=(y-std::clamp(y,row*sy,(row+1)*sy))/dy;
            if(u*u+v*v<=distance*distance+1e-6f)uncover(row*grid.cols+col);
        }
    }
    if(changed)++dirty_;
}

const MapFrame& Automap::frame(const Campaign& game,TextureSource& gui,bool minimap) {
    const auto& m=game.module;
    auto key=area_id(game);
    if(loaded_!=key) {
        base_.clear();full_={};mini_={};
        float dx,dy;
        if(slope(m.map,dx,dy) && gui.has("lbl_map"+m.area)) {
            auto texture=gui.find("lbl_map"+m.area);
            auto pixels=bitmap_pixels(texture);
            // Preserve the active subrectangle in higher-resolution overrides.
            base_.resize(width*height*4);
            for(int row=0;row<height;++row)for(int col=0;col<width;++col) {
                auto x=col*texture.width/512,y=row*texture.height/256;
                auto src=4*(y*texture.width+x);
                std::copy_n(pixels.data()+src,4,base_.data()+4*(row*width+col));
            }
        }
        loaded_=key;
    }
    if(base_.empty())return minimap?mini_:full_;
    auto& cells=fog_[key];
    Grid grid(m.map);
    if(shown_!=dirty_ || !full_.revision) {
        full_.width=width;full_.height=height;
        full_.pixels=base_;
        for(int row=0;row<height;++row)for(int col=0;col<width;++col) {
            if(!grid.visible(cells,(col+.5f)/width,(row+.5f)/height)) {
                auto pixel=full_.pixels.data()+4*(row*width+col);
                pixel[0]=pixel[1]=pixel[2]=0;
            }
        }
        full_.revision=revision();
        shown_=dirty_;
        mini_.revision=0;
    }
    float center_x=.5f,center_y=.5f;
    full_.markers.clear();
    auto marker=[&](const Entity& e,bool party) {
        MapMarker mark;
        auto& p=e.pose;
        if(!project(m,p.x,p.y,mark.x,mark.y) || mark.x<0 || mark.x>1 || mark.y<0 || mark.y>1)return;
        if(!party && !grid.visible(cells,mark.x,mark.y))return;
        mark.id=e.id;
        mark.party=party;
        mark.leader=e.id==game.leader;
        if(mark.leader) {center_x=mark.x;center_y=mark.y;}
        if(party) {
            mark.text=e.name;
            float x,y;
            if(project(m,p.x+p.dir_x,p.y+p.dir_y,x,y)) {
                float dx=(x-mark.x)*width,dy=(y-mark.y)*height;
                float norm=std::hypot(dx,dy);
                if(norm>1e-5f) {mark.dx=dx/norm;mark.dy=dy/norm;}
            }
        } else {
            if(e.map_note_ref==0xffffffffu)return;
            mark.text=game.expand(game.db->text(e.map_note_ref));
            if(mark.text.empty())return;
        }
        full_.markers.push_back(std::move(mark));
    };
    for(auto& [id,e]:game.entities)if(!e.removed && e.active && e.kind==ObjectKind::Waypoint &&
         e.has_map_note && e.map_note_enabled)marker(e,false);
    for(auto id:game.story.party)if(auto e=game.get(id);e && e->active)marker(*e,true);
    if(!minimap)return full_;
    // North-up view with the active leader at the center. An empty border
    // avoids shifting the player icon when walking beside the map edge.
    int side=std::clamp(144/std::max(m.map.zoom,1),64,192);
    int cx=static_cast<int>(std::lround(center_x*width));
    int cy=static_cast<int>(std::lround(center_y*height));
    int left=cx-side/2,top=cy-side/2;
    if(!mini_.revision || cx_!=cx || cy_!=cy) {
        cx_=cx;cy_=cy;
        mini_.width=mini_.height=static_cast<unsigned>(side);
        mini_.pixels.assign(side*side*4,0);
        int x0=std::max(0,left),x1=std::min(width,left+side);
        for(int y=std::max(0,top);y<std::min(height,top+side);++y)
            std::copy_n(full_.pixels.data()+4*(y*width+x0),4*(x1-x0),
                        mini_.pixels.data()+4*((y-top)*side+x0-left));
        mini_.revision=revision();
    }
    mini_.markers.clear();
    for(auto mark:full_.markers) {
        mark.x=(mark.x*width-left)/side;
        mark.y=(mark.y*height-top)/side;
        if(mark.x>=0 && mark.x<=1 && mark.y>=0 && mark.y<=1)mini_.markers.push_back(std::move(mark));
    }
    return mini_;
}
} // namespace k1
