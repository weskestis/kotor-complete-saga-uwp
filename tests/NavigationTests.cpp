// SPDX-License-Identifier: GPL-3.0-or-later
#include "Navigation.hpp"
#include "RoomWalk.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <algorithm>
#include <cassert>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace saga;
namespace {
using Mesh=std::vector<WalkTriangle>;
void slab(Mesh& mesh,float x0,float x1,float y0,float y1,float z0=0,float z1=0) {
    Vec3 a{x0,y0,z0},b{x1,y0,z0},c{x1,y1,z1},d{x0,y1,z1};
    mesh.push_back({a,b,c});
    mesh.push_back({a,d,c}); // reversed winding
}
Vec3 feet(const RoomWalker& w) {auto p=w.eye();p.z-=1.62f;return p;}
bool close(Vec3 a,Vec3 b) {return std::hypot(a.x-b.x,a.y-b.y,a.z-b.z)<.002f;}

// Follow real controller movement, without setting a new checkpoint between
// waypoints. The collision solver must be able to traverse each shortcut.
void replay(RoomWalker player,const std::vector<Vec3>& path) {
    assert(!path.empty() && player.place(path.front(),0));
    for(const auto goal:path) {
        for(int i=0;i<1000;++i) {
            const auto p=feet(player);
            const float dx=goal.x-p.x,dy=goal.y-p.y,len=std::hypot(dx,dy);
            if(len<.001f)break;
            player.step(std::min(1.f/60.f,len/3),dx/len,dy/len,0,0,false);
        }
        assert(close(feet(player),goal));
    }
}
}

int main() {
    Navigation nav;
    RoomWalker w;
    assert(nav.route({},{1,2,0}).empty() && !w.place({},0));

    // A narrow, off-centre doorway between two chambers. Going in a
    // straight line between start and end would pass through a solid wall.
    Mesh mesh;
    slab(mesh,-5,0,-3,5);
    slab(mesh,0,2,2.17f,2.74f);
    slab(mesh,2,8,-3,5);
    w.reset(mesh);
    nav.build(mesh);
    const Vec3 start{-2,-2,0},end{4,-2,0};
    auto path=nav.route(start,end);
    assert(path.size()>=4 && close(start,path.front()) && close(end,path.back()));
    replay(w,path);
    replay(w,nav.route(end,start));
    assert(nav.route(start,{-3,4,0}).size()==2);
    assert(close(nav.nearest({-2,-2,1}),start));
    assert(close(nav.nearest({-2,-8,0}),{-2,-2.77f,0}));

    // Saves restore exact facing, with invalid values or embedded positions
    // leaving all prior camera state untouched.
    assert(w.place({-2,-2,.1f},1.3f,.35f));
    const float nan=std::numeric_limits<float>::quiet_NaN();
    assert(!w.place({1,0,0},0));
    assert(!w.place({-2,-2,3},0));
    assert(!w.place({-2,-2,nan},0));
    assert(!w.place(end,nan) && !w.place(end,0,nan));
    assert(nav.route(start,{nan,0,0}).empty());
    assert(close(feet(w),start) && w.yaw()==1.3f && w.pitch()==.35f);
    assert(w.place(end,0,20) && w.pitch()==1.35f);

    // A small gap cannot be skipped, even if thinner than a trace step.
    // Stacked floors must not merge at matching XY locations.
    mesh.clear();
    slab(mesh,-4,0,-2,2);
    slab(mesh,.01f,4,-2,2);
    slab(mesh,-4,4,-2,2,4,4);
    w.reset(mesh);
    nav.build(mesh);
    path=nav.route({-2,0,0},{2,0,0});
    assert(path.back().x<-.229f && path.back().x>-.5f);
    replay(w,path);
    path=nav.route({-2,0,0},{-1,0,4});
    assert(path.back().z==0);
    replay(w,path);
    path=nav.route({-2,0,4},{2,0,4});
    assert(path.size()==2 && path.back().z==4);
    replay(w,path);

    // A ramp followed by a step. Preserve vertical waypoints along the way.
    mesh.clear();
    slab(mesh,-2,2,-4,0);
    slab(mesh,-2,2,0,5,0,2);
    slab(mesh,-2,2,5,9,2.2f,2.2f);
    w.reset(mesh);
    nav.build(mesh);
    path=nav.route({0,-2,0},{0,8,2.2f});
    assert(path.size()>2 && close(path.back(),{0,8,2.2f}));
    replay(w,path);
    replay(w,nav.route(path.back(),path.front()));

    // Reject unbounded work and preserve the working graph after failure.
    try {nav.build({{{0,0,0},{100000,0,0},{0,100000,0}}});assert(false);}
    catch(const std::runtime_error&) {}
    assert(close(nav.nearest(path.back()),path.back()));
    std::cout<<"Navigation, checkpoint and movement replay tests passed\n";
}
