// SPDX-License-Identifier: GPL-3.0-or-later
#include "Navigation.hpp"
#include "RoomWalk.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <queue>
#include <stdexcept>
#include <utility>

namespace saga {
namespace {
float squared(Vec3 a,Vec3 b) {
    const float x=a.x-b.x,y=a.y-b.y,z=a.z-b.z;
    return x*x+y*y+z*z;
}
float length(Vec3 a,Vec3 b) {return std::sqrt(squared(a,b));}
bool validPoint(Vec3 p) {
    return std::abs(p.x)<=100000 && std::abs(p.y)<=100000 && std::abs(p.z)<=100000;
}
using Index=std::size_t;
constexpr Index none=static_cast<Index>(-1);
struct Node {
    Vec3 feet;
    std::vector<Index> links;
    Index island{none};
};
}

struct Navigation::Graph {
    RoomWalker floor;
    std::vector<Node> nodes;

    explicit Graph(const std::vector<WalkTriangle>& walk) {
        floor.reset(walk);
        // Sample the WOK triangles, not their combined bounding box. Large
        // empty spaces between rooms or floors cost no grid storage. Keep
        // separate layers for walkways stacked over lower floors.
        constexpr float spacing=.375f;
        std::map<std::pair<int,int>,std::vector<Index>> cells;
        std::size_t budget=4000000;
        for(const auto& t:walk) {
            const auto a=t.a,b=t.b,c=t.c;
            const double bx=b.x-a.x,by=b.y-a.y,cx=c.x-a.x,cy=c.y-a.y;
            const double det=bx*cy-by*cx;
            if(std::abs(det)<1e-7)continue;
            const int x0=int(std::ceil(std::min({a.x,b.x,c.x})/spacing));
            const int x1=int(std::floor(std::max({a.x,b.x,c.x})/spacing));
            const int y0=int(std::ceil(std::min({a.y,b.y,c.y})/spacing));
            const int y1=int(std::floor(std::max({a.y,b.y,c.y})/spacing));
            if(x0>x1 || y0>y1)continue;
            const auto count=std::size_t(x1-x0+1)*std::size_t(y1-y0+1);
            if(count>budget)throw std::runtime_error("Navigation sampling limit reached");
            budget-=count;
            for(int y=y0;y<=y1;++y)for(int x=x0;x<=x1;++x) {
                Vec3 p{float(x)*spacing,float(y)*spacing,0};
                const auto u=((p.x-a.x)*cy-(p.y-a.y)*cx)/det;
                const auto v=((p.y-a.y)*bx-(p.x-a.x)*by)/det;
                if(u< -1e-6 || v< -1e-6 || u+v>1.000001)continue;
                p.z=float(a.z+u*(b.z-a.z)+v*(c.z-a.z));
                // Shift samples next to walls inward so even a narrow hatch
                // need not be perfectly aligned with the grid to be usable.
                if(!floor.settle(p,.014f,true))continue;
                auto& layer=cells[{x,y}];
                if(std::any_of(layer.begin(),layer.end(),[&](Index i){
                    return std::abs(nodes[i].feet.z-p.z)<.01f;
                }))continue;
                if(nodes.size()>=160000 || layer.size()>=16)
                    throw std::runtime_error("Navigation mesh too complex");
                layer.push_back(nodes.size());
                nodes.push_back({p,{}});
            }
        }
        if(nodes.empty())throw std::runtime_error("No navigation points on this floor");
        // Check diagonals as well as cardinal links, so two walkable cells
        // touching only at a corner cannot connect through a wall.
        for(const auto& cell:cells) {
            const auto x=cell.first.first,y=cell.first.second;
            for(const auto& offset:{std::pair<int,int>{1,-1},{1,0},{1,1},{0,1}}) {
                const auto other=cells.find({x+offset.first,y+offset.second});
                if(other==cells.end())continue;
                for(auto i:cell.second)for(auto j:other->second) {
                    const auto a=nodes[i].feet,b=nodes[j].feet;
                    if(std::abs(a.z-b.z)>1.4f)continue;
                    if(floor.trace(a,b)) {
                        nodes[i].links.push_back(j);
                        nodes[j].links.push_back(i);
                        continue;
                    }
                    // A hatch can be wider than the player but narrower than
                    // the grid plus clearance. Bend a link around its jamb.
                    Vec3 mid{(a.x+b.x)*.5f,(a.y+b.y)*.5f,(a.z+b.z)*.5f};
                    if(!floor.settle(mid,.045f,true) || !floor.trace(a,mid) ||
                       !floor.trace(mid,b))continue;
                    if(nodes.size()>=160000)throw std::runtime_error("Too many navigation links");
                    const auto k=nodes.size();
                    nodes.push_back({mid,{i,j}});
                    nodes[i].links.push_back(k);
                    nodes[j].links.push_back(k);
                }
            }
        }
        std::vector<Index> pending;
        for(Index i=0;i<nodes.size();++i) {
            if(nodes[i].island!=none)continue;
            pending.push_back(i);
            nodes[i].island=i;
            while(!pending.empty()) {
                const auto from=pending.back();pending.pop_back();
                for(auto j:nodes[from].links)if(nodes[j].island==none) {
                    nodes[j].island=i;pending.push_back(j);
                }
            }
        }
    }

    Index closest(Vec3 p,Index island=none,bool checkLink=false) const {
        float best=checkLink?2.25f:1e20f;
        Index result=none;
        for(Index i=0;i<nodes.size();++i) {
            const auto& n=nodes[i];
            if(island!=none && n.island!=island)continue;
            const float d=squared(p,n.feet);
            if(d<best && (!checkLink || floor.trace(p,n.feet))) {best=d;result=i;}
        }
        return result;
    }

    Vec3 nearest(Vec3 p) const {
        if(floor.settle(p,0,true))return p;
        const auto near=nodes[closest(p)].feet;
        // A prop may be above the ground or slightly embedded in the wall.
        // Try a vertical drop, then refine the nearest clear sample.
        Vec3 target{p.x,p.y,near.z};
        if(floor.settle(target,0,true))return target;
        return floor.approach(p,near);
    }

    std::vector<Vec3> route(Vec3 from,Vec3 to) const {
        from=nearest(from);
        const auto end=nearest(to);
        if(floor.trace(from,end))return {from,end};
        const Index first=closest(from,none,true);
        if(first==none)return {from};
        const auto island=nodes[first].island;
        Index last=closest(end,island,true);
        const bool exact=last!=none;
        if(!exact)last=closest(to,island);

        // A* on the walker's connected component, using Euclidean distance
        // as a lower bound. Only the predecessor chain survives the search.
        using Visit=std::pair<float,Index>;
        std::priority_queue<Visit,std::vector<Visit>,std::greater<Visit>> open;
        std::vector<float> cost(nodes.size(),1e20f);
        std::vector<Index> previous(nodes.size(),none);
        const auto target=nodes[last].feet;
        auto estimate=[&](Index i){return cost[i]+length(nodes[i].feet,target);};
        cost[first]=0;
        open.push({estimate(first),first});
        while(!open.empty()) {
            auto [value,i]=open.top();open.pop();
            if(i==last)break;
            if(value>estimate(i))continue;
            for(Index j:nodes[i].links) {
                const float next=cost[i]+length(nodes[i].feet,nodes[j].feet);
                if(next>=cost[j])continue;
                cost[j]=next;previous[j]=i;open.push({estimate(j),j});
            }
        }
        std::vector<Vec3> raw;
        raw.push_back(exact?end:floor.approach(to,target));
        for(auto i=last;i!=none;i=previous[i])raw.push_back(nodes[i].feet);
        raw.push_back(from);
        std::reverse(raw.begin(),raw.end());

        // Pull the path tight. Exponential probes keep long straight corridors
        // cheap, and every shortcut must still fit a player-sized disc.
        std::vector<Vec3> result{from};
        for(Index at=0;at+1<raw.size();) {
            Index next=at+1,limit=raw.size();
            for(Index step=2;next+1<raw.size();step*=2) {
                const auto test=std::min(at+step,raw.size()-1);
                if(!floor.trace(raw[at],raw[test])){limit=test;break;}
                next=test;
            }
            while(next+1<limit) {
                const auto test=(next+limit)/2;
                if(floor.trace(raw[at],raw[test]))next=test;
                else limit=test;
            }
            if(squared(result.back(),raw[next])>1e-8f)result.push_back(raw[next]);
            at=next;
        }
        return result;
    }
};

void Navigation::build(const std::vector<WalkTriangle>& walk) {
    graph_=std::make_shared<Graph>(walk);
}
Vec3 Navigation::nearest(Vec3 point) const {
    return graph_ && validPoint(point)?graph_->nearest(point):Vec3{};
}
std::vector<Vec3> Navigation::route(Vec3 start,Vec3 end) const {
    if(!graph_ || !validPoint(start) || !validPoint(end))return {};
    return graph_->route(start,end);
}
}
