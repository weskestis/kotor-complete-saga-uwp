// SPDX-License-Identifier: GPL-3.0-or-later
// KOTOR PC static scene path adapted from this project's src/RoomModel.cpp
// and src/RoomLoader.cpp at 85cb0bb. No VM addresses or legacy renderer state.
#include "geometry.hpp"
#include "resources.hpp"
#include <cmath>
#include <cstring>
#include <locale>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace k1 {
namespace {
using Bytes = std::vector<std::uint8_t>;
using Size = std::size_t;

void require(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

struct View {
    const std::uint8_t* data;
    Size length;
    void check(Size offset, Size count, Size stride=1) const {
        require(offset <= length && stride && count <= (length-offset)/stride,
                "Invalid MDL or MDX array");
    }
    std::uint32_t word(Size offset) const {
        check(offset,2);
        return std::uint32_t(data[offset]) | (std::uint32_t(data[offset+1]) << 8);
    }
    std::uint32_t dword(Size offset) const {
        return word(offset) | (word(offset+2) << 16);
    }
    float number(Size offset) const {
        auto bits=dword(offset);
        float value;
        static_assert(sizeof(value)==sizeof(bits), "Expected binary32");
        std::memcpy(&value,&bits,sizeof(value));
        require(std::isfinite(value) && std::abs(value)<=1.0e6f, "Invalid model coordinate");
        return value;
    }
    Position vector(Size offset) const {
        return {number(offset),number(offset+4),number(offset+8)};
    }
};

Position operator+(Position a, Position b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
Position operator-(Position a, Position b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
Position operator*(Position a, float s) { return {a.x*s,a.y*s,a.z*s}; }
Position cross(Position a, Position b) {
    return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
}
float squared(Position v) { return v.x*v.x+v.y*v.y+v.z*v.z; }

// The PC header stores scalar-first quaternions and parent-relative offsets.
struct Transform {
    Position x{1,0,0}, y{0,1,0}, z{0,0,1}, origin{};
    Position rotate(Position v) const { return x*v.x+y*v.y+z*v.z; }
    Position point(Position v) const { return origin+rotate(v); }
    Transform child(View mdl, Size node) const {
        const auto p=point(mdl.vector(node+16));
        const float w=mdl.number(node+28);
        const Position q=mdl.vector(node+32);
        const float n=w*w+squared(q);
        if (n<1.0e-14f) return {x,y,z,p};
        auto axis=[&](Position v) {
            const auto t=cross(q,v);
            return rotate(v+(t*w+cross(q,t))*(2.0f/n));
        };
        return {axis({1,0,0}),axis({0,1,0}),axis({0,0,1}),p};
    }
};

struct Model {
    View mdl,mdx;
    Geometry& scene;
    std::set<Size> visited;
    Size facesLeft=2000000;

    void mesh(Size h, const Transform& pose) {
        mdl.check(h,332);
        const Size count=mdl.word(h+304), faces=mdl.dword(h+12);
        if (!count || !faces || !mdl.data[h+313]) return; // hidden mesh
        const auto first=scene.vertices.size();
        require(first+count<=3000000 && faces<=facesLeft && scene.indices.size()+3*faces<=12000000,
                "Scene geometry exceeds limits");
        facesLeft-=faces;
        const Size stride=mdl.dword(h+252), pos=mdl.dword(h+260);
        const Size base=mdl.dword(h+324), local=mdl.dword(h+328);
        const bool embedded=(!stride || pos==0xffffffffu) && local && local!=0xffffffffu;
        if (embedded) mdl.check(local,count,12);
        else {
            require(stride<=4096 && pos+12<=stride,"Invalid MDX position stride");
            mdx.check(base,count,stride);
        }
        // The usual draw list is doubly indirect. A model with no draw list
        // can instead carry the indices in the last six bytes of each face.
        const bool packed=mdl.dword(h+192)==1;
        const Size offset=packed ? mdl.dword(mdl.dword(h+188)) : mdl.dword(h+8);
        require(offset!=0,"Missing room indices");
        const Size step=packed ? 6 : 32;
        mdl.check(offset,faces,step);

        for (Size i=0; i<count; ++i) {
            const auto v=embedded ? mdl.vector(local+i*12) : mdx.vector(base+i*stride+pos);
            const auto world=pose.point(v);
            require(squared(world) <= 1.0e12f, "Invalid transformed vertex");
            scene.vertices.push_back(world);
        }
        for (Size i=0; i<faces; ++i) {
            const Size at=offset+i*step+(packed ? 0 : 26);
            auto a=mdl.word(at), b=mdl.word(at+2), c=mdl.word(at+4);
            require(a<count && b<count && c<count, "Out-of-range room triangle index");
            const auto& v=scene.vertices;
            const auto n=cross(v[first+b]-v[first+a],v[first+c]-v[first+a]);
            if (squared(n)<1.0e-16f) continue;
            for (auto ix : {a,b,c}) scene.indices.push_back(static_cast<std::uint32_t>(first+ix));
        }
    }
    void node(Size at, const Transform& parent, unsigned depth) {
        require(at>=196 && depth<128 && visited.size()<32768 && visited.insert(at).second,
                "Invalid MDL node hierarchy");
        mdl.check(at,80);
        const auto pose=parent.child(mdl,at);
        const auto flags=mdl.word(at);
        // Exclude walkmeshes, skins, animation-only and effect geometry.
        if ((flags&0x20) && !(flags&0x0ac0)) mesh(at+80,pose);
        const Size children=mdl.dword(at+44), count=mdl.dword(at+48);
        require(count<=32768-visited.size(),"Too many MDL child nodes");
        if (count) mdl.check(children,count,4);
        for (Size i=0; i<count; ++i) node(mdl.dword(children+4*i),pose,depth+1);
    }
};

void room(Geometry& out, const Bytes& mdl, const Bytes& mdx, Position origin) {
    const View file{mdl.data(),mdl.size()};
    file.check(0,12);
    const Size length=file.dword(4), vertices=file.dword(8);
    require(file.dword(0)==0 && length>=196 && length<=mdl.size()-12 && vertices<=mdx.size(),
            "Incomplete PC room model");
    const View body{mdl.data()+12,length}; // MDL offsets exclude the file header.
    require(body.dword(0)==4273776, "Expected a KOTOR I PC model");
    Model model{body,{mdx.data(),vertices ? vertices : mdx.size()},out,{}};
    Transform root;
    root.origin=origin;
    model.node(body.dword(40),root,0);
    ++out.rooms;
}
} // namespace

Geometry load_geometry(const Resources& db, std::string layout) {
    const auto lyt=db.read(std::move(layout),3000);
    require(lyt.size()<=1024*1024,"Oversized PC layout");
    std::istringstream input(std::string(lyt.begin(),lyt.end()));
    input.imbue(std::locale::classic());
    std::string token;
    while (input>>token && token!="roomcount") {}
    unsigned count=0;
    require((input>>count) && count && count<=512,"Invalid PC layout room count");
    Geometry scene;
    for (unsigned i=0; i<count; ++i) {
        std::string name;
        Position origin;
        require((input>>name>>origin.x>>origin.y>>origin.z) && squared(origin)<=1.0e12f,
                "Invalid room placement in layout");
        try {
            room(scene,db.read(name,2002),db.read(name,3008),origin);
        } catch (const std::runtime_error& e) {
            throw std::runtime_error(name+": "+e.what());
        }
    }
    require(!scene.indices.empty(),"No visible room triangles in this layout");
    return scene;
}
} // namespace k1
