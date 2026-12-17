// SPDX-License-Identifier: GPL-3.0-or-later
#include "RoomModel.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using Bytes=std::vector<std::uint8_t>;
using U32=std::uint32_t;
void put(Bytes& data,std::size_t p,U32 v) {
    for(unsigned i=0;i<4;++i)data.at(p+i)=static_cast<std::uint8_t>(v>>(8*i));
}
void real(Bytes& data,std::size_t p,float f) {
    U32 bits;
    std::memcpy(&bits,&f,4);
    put(data,p,bits);
}
bool nearValue(float a,float b){return std::abs(a-b)<0.0001f;}

// Synthetic fixture with a translated and rotated parent, one visible mesh
// and a separate AABB child. All MDL offsets are relative to the file header.
constexpr unsigned root=12+196,children=root+80,part=children+8,mesh=part+80;
constexpr unsigned walk=mesh+340,walkMesh=walk+80,walkPositions=walkMesh+340;
constexpr unsigned faces=walkPositions+36,table=faces+32,drawList=table+4;
struct Binary {
    Bytes mdl=Bytes(drawList+6),mdx=Bytes(8+36*3);
    explicit Binary(bool k2) {
        put(mdl,4,static_cast<U32>(mdl.size()-12));put(mdl,8,static_cast<U32>(mdx.size()));
        put(mdl,12,k2?4285200:4273776);
        put(mdl,52,root-12);put(mdl,56,3);
        put(mdl,root,1);
        real(mdl,root+16,5);real(mdl,root+20,2);real(mdl,root+24,3);
        real(mdl,root+28,std::sqrt(0.5f));real(mdl,root+40,std::sqrt(0.5f));
        put(mdl,root+44,children-12);put(mdl,root+48,2);
        put(mdl,children,part-12);put(mdl,children+4,walk-12);
        put(mdl,part,0x21);real(mdl,part+16,1);real(mdl,part+28,1);
        put(mdl,mesh+8,faces-12);put(mdl,mesh+12,1);
        real(mdl,mesh+60,1);real(mdl,mesh+64,0.5f);
        std::memcpy(mdl.data()+mesh+88,"FLooR_01",8);
        put(mdl,mesh+188,table-12);put(mdl,mesh+192,1);put(mdl,table,drawList-12);
        put(mdl,mesh+252,36);put(mdl,mesh+256,35);
        put(mdl,mesh+260,4);put(mdl,mesh+264,16);put(mdl,mesh+272,28);
        put(mdl,mesh+304,(1u<<16)|3);mdl[mesh+313]=1;
        put(mdl,mesh+(k2?332:324),8);
        mdl[faces+28]=1;mdl[faces+30]=2;mdl[drawList+2]=1;mdl[drawList+4]=2;
        put(mdl,walk,0x221);real(mdl,walk+28,1);
        put(mdl,walkMesh+304,3);put(mdl,walkMesh+(k2?336:328),walkPositions-12);
        real(mdl,walkPositions+12,3);real(mdl,walkPositions+28,4);real(mdl,walkPositions+32,2);
        for(unsigned i=0;i<3;++i) {
            auto p=8+i*36;
            if(i==1)real(mdx,p+4,1);
            if(i==2)real(mdx,p+8,1);
            real(mdx,p+16,1);real(mdx,p+28,0.75f);real(mdx,p+32,0.125f);
        }
    }
};

void reject(const Binary& data) {
    saga::Room room;room.parts.resize(1);room.parts.front().texture="existing";
    saga::ModelWalkBounds b;
    try {
        saga::decodeRoomModel(room,data.mdl,data.mdx,false,&b);
        assert(false && "Malformed MDL/MDX accepted");
    } catch(const std::runtime_error&) {
        assert(!b.valid && room.parts.size()==1 && room.parts.front().texture=="existing");
    }
}
}

int main() {
    for(bool k2:{false,true}) {
        Binary fixture(k2);
        saga::Room room;
        saga::ModelWalkBounds b;
        saga::decodeRoomModel(room,fixture.mdl,fixture.mdx,!k2,&b); // Detect PC variant from the model.
        assert(room.parts.size()==1 && room.walk.empty());
        const auto& p=room.parts.front();
        assert(p.texture=="floor_01" && p.indices==std::vector<U32>({0,1,2}));
        assert(p.vertices.size()==3 && p.vertices[1].color==0xff8000);
        assert(nearValue(p.vertices[0].position.x,5) && nearValue(p.vertices[0].position.y,3));
        assert(nearValue(p.vertices[1].position.y,4) && nearValue(p.vertices[2].position.x,4));
        assert(nearValue(p.vertices[1].normal.y,1) && nearValue(p.vertices[1].normal.x,0));
        assert(nearValue(p.vertices[0].u,0.75f) && nearValue(p.vertices[0].v,0.875f));
        assert(b.valid && nearValue(b.low.x,1) && nearValue(b.high.y,5) && nearValue(b.high.z,5));

        // A mesh without the alternate draw list or normals uses face indices
        // and derived normals. A suspicious texture reference is never a path.
        auto flat=fixture;
        put(flat.mdl,mesh+192,0);put(flat.mdl,mesh+256,3);
        flat.mdl[mesh+88]='/';
        saga::decodeRoomModel(room,flat.mdl,flat.mdx,k2);
        assert(room.parts.size()==2 && room.parts.back().texture.empty());
        assert(nearValue(room.parts.back().vertices[2].normal.z,1));
        for(auto off:{0u,4u,8u,52u,root+44,root+48,children,children+4,table,mesh+252,mesh+260,
                      mesh+12,mesh+(k2?332:324),walkMesh+(k2?336:328)}) {
            auto broken=fixture;put(broken.mdl,off,0xfffffffeu);reject(broken);
        }
        auto cycle=fixture;put(cycle.mdl,children+4,root-12);reject(cycle);
        auto badIndex=fixture;badIndex.mdl[drawList+4]=3;reject(badIndex);
        auto badVertex=fixture;real(badVertex.mdx,12,std::numeric_limits<float>::quiet_NaN());reject(badVertex);
        auto hidden=fixture;hidden.mdl[mesh+313]=0;reject(hidden);
        for(std::size_t i=0;i<fixture.mdl.size();++i) {
            auto shortFile=fixture;shortFile.mdl.resize(i);reject(shortFile);
        }
        for(std::size_t i=0;i<fixture.mdx.size();++i) {
            auto shortFile=fixture;shortFile.mdx.resize(i);reject(shortFile);
        }
    }
    std::cout<<"Static PC K1/K2 room meshes, UVs, transforms, AABB and invalid inputs passed\n";
}
