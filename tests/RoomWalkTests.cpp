// SPDX-License-Identifier: GPL-3.0-or-later
#include "RoomWalk.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace saga;
using Data=std::vector<std::uint8_t>;
using Floor=std::vector<WalkTriangle>;

namespace {
template<class F> void invalid(F fn) {
    try {fn();} catch(const std::runtime_error&){return;}
    assert(false && "Expected invalid walkmesh to be rejected");
}
void put(Data& dst,std::size_t offset,std::uint32_t v) {
    for(unsigned i=0;i<4;++i)dst.at(offset+i)=std::uint8_t(v>>(8*i));
}
void putFloat(Data& dst,std::size_t offset,float value) {
    std::uint32_t word;
    std::memcpy(&word,&value,4);
    put(dst,offset,word);
}
Data sampleWok() {
    Data d(228);
    std::memcpy(d.data(),"BWM V1.0",8);
    put(d,8,1);putFloat(d,60,40); // header offset must not be applied
    put(d,72,5);put(d,76,136);put(d,80,2);put(d,84,196);put(d,88,220);
    std::size_t v=136;
    for(float n:{0,0,1, 8,0,1, 8,8,1, 0,8,1, -1,10,2}){putFloat(d,v,n);v+=4;}
    for(auto id:{0,1,2, 0,2,3}){put(d,v,id);v+=4;}
    put(d,220,10);put(d,224,7);
    return d;
}
void rect(Floor& floor,float x0,float x1,float y0,float y1,float z0=0,float z1=0) {
    Vec3 a{x0,y0,z0},b{x1,y0,z0},c{x1,y1,z1},d{x0,y1,z1};
    floor.push_back({a,b,c});
    floor.push_back({a,d,c}); // opposite winding
}
void go(RoomWalker& w,float side,float forward,int frames=120,bool sprint=false) {
    for(int i=0;i<frames;++i)w.step(1.0f/60,side,forward,0,0,sprint);
}
bool close(float a,float b) {return std::abs(a-b)<.002f;}
}

int main() {
    auto bytes=sampleWok();
    Vec3 low{},high{};
    auto walk=decodeWalkmesh(bytes,&low,&high);
    assert(walk.size()==1 && walk.front().a.x==0 && walk.front().c.z==1);
    assert(low.x==-1 && high.y==10 && high.z==2);
    for(std::size_t i=0;i<bytes.size();++i) {
        Data prefix(bytes.begin(),bytes.begin()+i);
        invalid([&] {decodeWalkmesh(prefix);});
    }
    for(int i:{0,4,8,72,76,80,84,88,136,196,216,220}){
        auto bad=bytes;put(bad,i,0xffffffffu);
        invalid([&] {decodeWalkmesh(bad);});
    }
    put(bytes,88,196);invalid([&]{decodeWalkmesh(bytes);});
    RoomWalker w;
    invalid([&]{w.reset({});});
    invalid([&]{w.reset({{{0,0,0},{1,1,0},{0,0,1}}});});
    invalid([&]{w.reset({{{0,0,0},{0,1,4},{1,0,0}}});});
    invalid([&]{w.reset({{{0,0,0},{.2f,0,0},{0,.2f,0}}});});

    // Centroid (0,0) with room to test all movement axes.
    walk.clear();rect(walk,-20,10,-10,20);
    w.reset(walk);
    for(int rate:{24,30,60,120}) {
        w.restart();
        for(int i=0;i<rate;++i)w.step(1.0f/rate,0,1,0,0,false);
        assert(close(w.eye().x,0) && close(w.eye().y,3) && close(w.eye().z,1.62f));
        w.restart();
        for(int i=0;i<rate;++i)w.step(1.0f/rate,1,1,0,0,true);
        assert(close(std::hypot(w.eye().x,w.eye().y),5));
    }
    w.restart();
    for(int i=0;i<60;++i)w.step(1.f/60,0,0,1.5707963f/2.55f,1,false);
    assert(close(w.yaw(),1.5707963f) && close(w.pitch(),1.35f));
    go(w,0,1,60);
    assert(close(w.eye().x,3) && close(w.eye().y,0));
    w.restart();w.step(10,0,1,0,0,true);
    assert(close(w.eye().y,.5f));
    w.step(1.f/60,std::numeric_limits<float>::quiet_NaN(),0,0,0,false);
    assert(close(w.eye().x,0));

    // Walls, corners, sliding, and a 2 cm gap which is smaller than one
    // sprint substep. No teleport to the land beyond the gap.
    walk.clear();rect(walk,-4,2,-2,4);rect(walk,-4,2,4.02f,20);
    w.reset(walk);go(w,0,1,120,true);
    assert(close(w.eye().y,3.77f));
    go(w,1,1,60);
    assert(close(w.eye().x,1.77f) && close(w.eye().y,3.77f));
    go(w,-1,1,60);
    assert(w.eye().x<0 && close(w.eye().y,3.77f));

    // One large tile touches two smaller tiles. Walk the seam up a ramp,
    // step onto a shallow riser, then stop before a dangerous drop.
    walk.clear();rect(walk,-4,2,-1,2);
    rect(walk,-4,0,2,5,0,1.5f);rect(walk,0,2,2,5,0,1.5f);
    rect(walk,-4,2,5,7,1.7f,1.7f);rect(walk,-4,2,7,10);
    w.reset(walk);go(w,0,1,60);
    assert(close(w.eye().y,3) && close(w.eye().z,2.12f));
    go(w,0,1,120);
    assert(close(w.eye().y,6.77f) && close(w.eye().z,3.32f));
    go(w,0,-1,150);
    assert(close(w.eye().z,1.62f));
    // An elevated surface over the same XY footprint must not pull the
    // walker off its own floor or introduce a wall in the space underneath.
    walk.clear();rect(walk,-8,4,-4,8);rect(walk,-1,1,1,2,4,4);
    w.reset(walk);go(w,0,1,60);
    assert(close(w.eye().y,3) && close(w.eye().z,1.62f));
    // Two adjoining sections. The selected room has two triangles and
    // a single exit on its right, which should be in front of the camera.
    walk.clear();rect(walk,-4,2,-2,4);rect(walk,2,10,-2,4);
    w.reset(walk,2);
    const auto towardsExit=w.yaw();
    assert(towardsExit>1.1f && towardsExit<1.11f);
    go(w,0,1,60);
    assert(w.eye().x>2.5f && w.eye().y>1);
    w.restart();
    assert(close(w.yaw(),towardsExit) && close(w.eye().x,0));
    std::cout<<"WOK data, grounding, movement, wall slide, ramps, steps and drop checks passed\n";
}
