// SPDX-License-Identifier: GPL-3.0-or-later
#include "ActorModel.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace {
using Bytes=std::vector<std::uint8_t>;
using U32=std::uint32_t;
void word(Bytes& out,std::size_t offset,U32 value) {
    std::memcpy(out.data()+offset,&value,4);
}
void number(Bytes& out,std::size_t offset,float value) {
    std::memcpy(out.data()+offset,&value,4);
}
constexpr std::size_t nv=76,ni=80,frames=84,duration=88,base=92,tri=base+32*3,motion=tri+4*3;
Bytes fixture() {
    Bytes b(motion+16*3*2);
    std::memcpy(b.data(),"ACT1",4);word(b,4,1);
    std::memcpy(b.data()+8,"test",4);word(b,40,1);
    std::memcpy(b.data()+44,"diffuse",7);
    word(b,nv,3);word(b,ni,3);word(b,frames,2);number(b,duration,1.f);
    for(unsigned i=0;i<3;++i) {
        number(b,base+32*i+12,1.f); // normal along +X
        word(b,tri+i*4,i);
        b[motion+3*16+16*i+1]=0x20; // +1 m on X in frame 2
    }
    number(b,base+32,1.f);number(b,base+64+4,1.f);
    return b;
}
saga::GameFile source(const char* path,const Bytes& bytes) {
    return {path,[bytes](){return std::make_unique<std::istringstream>(std::string(bytes.begin(),bytes.end()));}};
}
saga::GameFiles catalog(const Bytes& data) {
    // A 1x1 RGB TGA.
    Bytes image(21);image[2]=2;image[12]=image[14]=1;image[16]=24;image[20]=255;
    return {{source("Data/Actors.kact",data),source("TexturePacks/diffuse.tga",image)}};
}
void reject(const Bytes& data) {
    saga::Room room;room.parts.emplace_back();
    try {
        saga::appendActors(room,catalog(data),{{"test",{}}});
        assert(false && "Bad ACT1 accepted");
    } catch(const std::runtime_error&) {
        assert(room.parts.size()==1 && room.parts.front().actor==-1 && room.textures.empty());
    }
}
}

int main() {
    auto data=fixture();
    saga::Room room;room.parts.emplace_back();
    saga::appendActors(room,catalog(data),{{"",{}},{"test",{3,4,5},1.570796327f},{"test",{}}});
    assert(room.parts.size()==3 && room.parts[0].actor==-1);
    const auto& a=room.parts[1];const auto& b=room.parts[2];
    assert(a.actor==1 && b.actor==2 && a.motion && a.motion==b.motion);
    assert(a.motion->samples.size()==48 && a.motion->samples[24]==8192);
    assert(a.motion->duration==1.f && a.motion->frames==2);
    assert(a.pivot.z==5.f && std::abs(a.vertices[1].position.x-3.f)<.0001f);
    assert(std::abs(a.vertices[1].position.y-3.f)<.0001f && a.vertices[1].position.z==5.f);
    assert(std::abs(a.vertices[1].normal.y+1.f)<.0001f && b.vertices[1].position.x==1.f);
    assert(room.textures.size()==1 && room.textures.at("diffuse").rgba[0]==255);
    for(std::size_t i=0;i<data.size();++i) {
        auto partial=data;partial.resize(i);reject(partial);
    }
    for(auto i:std::vector<std::size_t>{0,4,8,40,44,nv,ni,frames,tri,tri+4,tri+8}) {
        auto invalid=data;word(invalid,i,0xffffffffu);reject(invalid);
    }
    for(auto i:{base,base+12,duration}) {
        auto invalid=data;number(invalid,i,std::numeric_limits<float>::quiet_NaN());reject(invalid);
    }
    auto extra=data;extra.push_back(0);reject(extra);
    data.resize(motion);word(data,frames,0);number(data,duration,0);
    saga::appendActors(room,catalog(data),{{"test",{}}});
    assert(!room.parts.back().motion);
    std::cout<<"Actor placement, shared motion, textures, bounds and truncation checks passed\n";
}
