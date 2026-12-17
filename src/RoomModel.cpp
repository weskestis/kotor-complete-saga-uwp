// SPDX-License-Identifier: GPL-3.0-or-later
#include "RoomModel.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <stdexcept>
#include <unordered_set>

namespace saga {
namespace {
// PC Odyssey layout references: OpenKotOR/PyKotor wiki/MDL-MDX-File-Format.md,
// modawan/reone src/libs/graphics/format/mdlmdxreader.cpp and
// xoreos/xoreos src/graphics/aurora/model_kotor.cpp.
using Bytes=std::vector<std::uint8_t>;
using Size=std::size_t;
using U32=std::uint32_t;

void require(bool valid,const char* message) {
    if(!valid)throw std::runtime_error(message);
}

// File offsets are unsigned on disk. Widen before adding, and check array
// counts by division so malformed offsets cannot wrap a byte count.
struct View {
    const std::uint8_t* data;
    Size length;
    void check(Size off,Size count,Size stride=1) const {
        require(off<=length && stride && count<=(length-off)/stride,"Incomplete room MDL/MDX");
    }
    U32 word(Size off) const {
        check(off,2);
        return U32(data[off])|(U32(data[off+1])<<8);
    }
    U32 dword(Size off) const {
        return word(off)|(word(off+2)<<16);
    }
    float number(Size off) const {
        const auto bits=dword(off);
        float f;
        static_assert(sizeof(f)==sizeof(bits),"Expected 32-bit float");
        std::memcpy(&f,&bits,sizeof(f));
        require(std::isfinite(f) && std::abs(f)<=1.0e6f,"Invalid model coordinate");
        return f;
    }
    Vec3 vector(Size off) const {return {number(off),number(off+4),number(off+8)};}
    std::string texture(Size off) const {
        check(off,32);
        std::string result;
        for(Size i=0;i<32 && data[off+i];++i) {
            const auto c=data[off+i];
            if(c<32 || c>126 || c=='/' || c=='\\' || c==':' || c=='.')return {};
            result.push_back(static_cast<char>(c>='A' && c<='Z'?c+32:c));
        }
        return result=="null"?std::string{}:result;
    }
};

Vec3 add(Vec3 a,Vec3 b) {return {a.x+b.x,a.y+b.y,a.z+b.z};}
Vec3 sub(Vec3 a,Vec3 b) {return {a.x-b.x,a.y-b.y,a.z-b.z};}
Vec3 mul(Vec3 a,float s) {return {a.x*s,a.y*s,a.z*s};}
Vec3 cross(Vec3 a,Vec3 b) {return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
float length2(Vec3 a) {return a.x*a.x+a.y*a.y+a.z*a.z;}
Vec3 unit(Vec3 a) {
    const float len=length2(a);
    return len>1.0e-14f?mul(a,1.0f/std::sqrt(len)):Vec3{0,0,1};
}

// A rigid transform is enough for the node rest pose. Header rotation is
// scalar first. Animation controllers and animation scale do not apply here.
struct Transform {
    Vec3 x{1,0,0},y{0,1,0},z{0,0,1},origin{};
    Vec3 rotate(Vec3 v) const {
        return add(add(mul(x,v.x),mul(y,v.y)),mul(z,v.z));
    }
    Vec3 point(Vec3 local) const {return add(origin,rotate(local));}
    Transform child(View src,Size node) const {
        float w=src.number(node+28);
        Vec3 xyz=src.vector(node+32);
        const float len=w*w+length2(xyz);
        if(len<1.0e-14f)return {x,y,z,point(src.vector(node+16))};
        auto axis=[&](Vec3 v) {
            const auto t=cross(xyz,v);
            return rotate(add(v,mul(add(mul(t,w),cross(xyz,t)),2.0f/len)));
        };
        return {axis({1,0,0}),axis({0,1,0}),axis({0,0,1}),point(src.vector(node+16))};
    }
};

U32 diffuseColor(Vec3 diffuse) {
    // Keep untextured surfaces readable even with a baked black material.
    if(length2(diffuse)<0.005f)return 0xa9b6c0;
    const auto channel=[](float value){return U32(std::clamp(value,0.0f,1.0f)*255+0.5f);};
    return (channel(diffuse.x)<<16)|(channel(diffuse.y)<<8)|channel(diffuse.z);
}

struct Model {
    View mdl,mdx;
    bool sequel;
    std::vector<RoomPart> parts;
    ModelWalkBounds bounds;
    std::unordered_set<Size> visited;
    Size remainingVertices=1500000,remainingFaces=2000000;
    static constexpr Size maxNodes=32768;

    Model(View model,View geometry,bool kotor2):mdl(model),mdx(geometry),sequel(kotor2){}

    void include(Vec3 p) {
        if(!bounds.valid){bounds={p,p,true};return;}
        auto& lo=bounds.low;auto& hi=bounds.high;
        lo={std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
        hi={std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
    }

    void mesh(Size h,const Transform& pose,bool walkMesh) {
        const Size tail=sequel?332:324;
        mdl.check(h,tail+8);
        const Size vertices=mdl.word(h+304),faces=mdl.dword(h+12);
        if(!vertices || (!walkMesh && (!mdl.data[h+313] || !faces)))return;
        require(vertices<=remainingVertices,"Room vertex limit exceeded");
        remainingVertices-=vertices;
        const Size stride=mdl.dword(h+252),base=mdl.dword(h+tail);
        const Size coordinates=mdl.dword(h+tail+4);
        const U32 mask=mdl.dword(h+256),pos=mdl.dword(h+260);
        const U32 normal=mdl.dword(h+264),uv=mdl.dword(h+272);
        const bool mdlPositions=(walkMesh || !stride || pos==0xffffffffu) &&
                                coordinates!=0 && coordinates!=0xffffffffu;
        if(mdlPositions)mdl.check(coordinates,vertices,12);
        else if(walkMesh && (!stride || pos==0xffffffffu))return;
        if(!mdlPositions || (!walkMesh && stride)) {
            require(stride>0 && stride<=4096,"Invalid MDX record size");
            mdx.check(base,vertices,stride);
            if(!mdlPositions)require(Size(pos)+12<=stride,"Invalid MDX position offset");
        }
        auto position=[&](Size i) {
            return pose.point(mdlPositions?mdl.vector(coordinates+i*12):mdx.vector(base+i*stride+pos));
        };
        if(walkMesh) {
            for(Size i=0;i<vertices;++i)include(position(i));
            return;
        }
        require(parts.size()<8192 && faces<=remainingFaces,"Room triangle limit exceeded");
        remainingFaces-=faces;
        const bool useNormal=stride && normal!=0xffffffffu && (mask&32);
        const bool useUv=stride && uv!=0xffffffffu && (mask&2);
        require(!useNormal || Size(normal)+12<=stride,"Invalid MDX normal offset");
        require(!useUv || Size(uv)+8<=stride,"Invalid MDX UV offset");

        // The indexed draw list is addressed via a table of offsets. If a
        // writer omitted the list, each 32-byte face also stores its triplet.
        const Size lists=mdl.dword(h+192);
        Size indices=mdl.dword(h+8),step=32;
        if(lists==1) {
            indices=mdl.dword(mdl.dword(h+188));
            require(indices!=0,"Missing MDL index data");
            step=6;
        } else {
            require(indices!=0,"Missing MDL face data");
        }
        mdl.check(indices,faces,step);
        if(step==32)indices+=26;
        RoomPart part;
        if(useUv)part.texture=mdl.texture(h+88);
        const U32 color=diffuseColor(mdl.vector(h+60));
        part.vertices.reserve(vertices);
        for(Size i=0;i<vertices;++i) {
            const Size record=base+i*stride;
            RoomVertex v{};
            v.position=position(i);
            v.color=color;
            if(useNormal)v.normal=pose.rotate(mdx.vector(record+normal));
            if(useUv){v.u=mdx.number(record+uv);v.v=1.0f-mdx.number(record+uv+4);}
            part.vertices.push_back(v);
        }
        part.indices.reserve(faces*3);
        for(Size i=0;i<faces;++i) {
            const Size f=indices+i*step;
            const auto a=mdl.word(f),b=mdl.word(f+2),c=mdl.word(f+4);
            require(a<vertices && b<vertices && c<vertices,"Invalid MDL triangle index");
            auto& verts=part.vertices;
            const auto n=cross(sub(verts[b].position,verts[a].position),sub(verts[c].position,verts[a].position));
            if(length2(n)<1.0e-16f)continue;
            for(auto index:{a,b,c}) {
                auto& vertex=verts[index];
                if(!useNormal)vertex.normal=add(vertex.normal,n);
                else if(length2(vertex.normal)<1.0e-14f)vertex.normal=unit(n);
                part.indices.push_back(index);
            }
        }
        for(auto& vertex:part.vertices)vertex.normal=unit(vertex.normal);
        if(!part.indices.empty())parts.push_back(std::move(part));
    }

    void node(Size offset,const Transform& parent,unsigned depth) {
        require(offset>=196 && depth<128 && visited.size()<maxNodes &&
                visited.insert(offset).second,"Invalid MDL node tree");
        mdl.check(offset,80);
        const auto pose=parent.child(mdl,offset);
        const auto flags=mdl.word(offset);
        // Static geometry and rigid dangly meshes only. Exclude skin,
        // animation-only and special effect nodes, but visit their children.
        if((flags&0x20) && !(flags&0x08c0))mesh(offset+80,pose,(flags&0x200)!=0);
        const Size children=mdl.dword(offset+44),count=mdl.dword(offset+48);
        require(count<=maxNodes-visited.size(),"Too many MDL child nodes");
        if(count)mdl.check(children,count,4);
        for(Size i=0;i<count;++i)node(mdl.dword(children+i*4),pose,depth+1);
    }
};
}

void decodeRoomModel(Room& room,const Bytes& mdl,const Bytes& mdx,bool kotor2,ModelWalkBounds* bounds) {
    const View file{mdl.data(),mdl.size()};
    require(file.dword(0)==0,"Expected a binary PC room model");
    const Size modelSize=file.dword(4),geometrySize=file.dword(8);
    require(modelSize>=196 && (modelSize<=mdl.size()-12 || modelSize==mdl.size()),"Incomplete room MDL");
    require(!mdx.empty() && geometrySize<=mdx.size(),"Missing or incomplete room MDX");
    // The 12-byte file header is excluded from all MDL pointers. Some tools
    // count it in the declared file length. MDX offsets are absolute.
    View model{mdl.data()+12,std::min(modelSize,mdl.size()-12)};
    const auto version=model.dword(0);
    require(version!=4254992 && version!=4285872,"Use PC room files");
    if(version==4273776 || version==4285200)kotor2=version==4285200;
    Model decoder(model,{mdx.data(),geometrySize?geometrySize:mdx.size()},kotor2);
    decoder.node(model.dword(40),Transform{},0);
    require(!decoder.parts.empty(),"No visible static room geometry");
    room.parts.insert(room.parts.end(),std::make_move_iterator(decoder.parts.begin()),
                      std::make_move_iterator(decoder.parts.end()));
    if(bounds)*bounds=decoder.bounds;
}
}
