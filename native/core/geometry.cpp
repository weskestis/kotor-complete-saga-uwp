// SPDX-License-Identifier: GPL-3.0-or-later
// KOTOR PC static scene path adapted from this project's src/RoomModel.cpp
// and src/RoomLoader.cpp at 85cb0bb. No VM addresses or legacy renderer state.
#include "geometry.hpp"
#include "animation.hpp"
#include "cinematic.hpp"
#include "resources.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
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
    float uv(Size at) const {
        // The retail Manaan and Korriban wall assets have uninitialised
        // texel coordinates on isolated seams. Keep position checks strict.
        const auto bits=dword(at);
        if(bits==0xfeffffeeu || bits==0xf149f2cau) return 0;
        return number(at);
    }
    std::string name(Size at,Size cap) const {
        check(at,1);
        std::string out;
        for(Size i=0;i<cap && at+i<length && data[at+i];++i) {
            const auto c=data[at+i];
            if(c<32 || c>126 || c=='/' || c=='\\' || c==':') return {};
            out+=static_cast<char>(c>='A' && c<='Z' ? c+32 : c);
        }
        return out=="null" ? std::string{} : out;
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

struct Attachments {
    Transform head{},right{},left{},mask{};
    bool hasRight=false,hasLeft=false,hasMask=false;
    bool character=false;
};
struct Model {
    View mdl,mdx;
    Geometry& scene;
    std::set<Size> visited;
    Size facesLeft=2000000;
    int object=-1;
    Attachments hooks{};
    std::string proxy{};
    bool effectsOnly=false;
    std::uint32_t room=0,firstJoint=0;
    bool title=false,mine=false;

    // Static MDL property tracks have the same descriptor layout as the
    // motion curves. Read only the default value on the rest-pose node.
    template<class F>
    void properties(Size node,F use) const {
        const Size keys=mdl.dword(node+56),count=mdl.dword(node+60);
        const Size values=mdl.dword(node+68),size=mdl.dword(node+72);
        require(count<=1024,"Excessive model properties");
        if(!count) return;
        mdl.check(keys,count,16);
        if(size) mdl.check(values,size,4);
        for(Size k=0;k<count;++k) {
            const Size at=keys+16*k;
            const unsigned type=mdl.dword(at);
            const Size width=mdl.data[at+12]&15,first=mdl.word(at+10);
            if(type==8 || type==20 || !mdl.word(at+6) || (width!=1 && width!=3)) continue;
            require(first+width<=size,"Invalid model property");
            use(type,values+4*first,width);
        }
    }
    void light(Size node,const Transform& pose) {
        const Size h=node+80;
        mdl.check(h,92);
        if(!mdl.dword(h+72) && !mdl.dword(h+76)) return;
        PointLight p;
        p.origin=pose.origin;
        p.shadow=mdl.dword(h+80)!=0;
        properties(node,[&](unsigned type,Size at,Size width) {
            if(type==76 && width==3) p.color=mdl.vector(at);
            // Outdoor key lights are placed hundreds of metres from the
            // playable layout. Their authored radii can exceed 10 km.
            if(type==88) p.radius=std::clamp(mdl.number(at),0.f,32768.f);
            if(type==140) p.brightness=std::clamp(mdl.number(at),0.f,8.f);
        });
        if(p.radius>.01f && p.brightness>0 && scene.lights.size()<4096) scene.lights.push_back(p);
    }
    void emitter(Size node,const Transform& pose) {
        const Size h=node+80;
        mdl.check(h,160);
        const auto update=mdl.name(h+32,32);
        if(update!="fountain" && update!="single" && !((effectsOnly || mine) && update=="explosion")) return;
        Emitter p;
        p.texture=mdl.name(h+128,32);
        if(p.texture.empty()) return;
        const auto render=mdl.name(h+64,32);
        p.additive=mdl.name(h+96,32)=="lighten";
        p.single=update=="single";
        p.explosion=update=="explosion";
        p.upright=render=="billboard_to_world_z" || render=="aligned_to_world_z";
        p.origin=pose.origin; p.x=pose.x; p.y=pose.y; p.z=pose.z;
        p.object=object;
        p.columns=std::clamp(mdl.dword(h+20),1u,128u);
        p.rows=std::clamp(mdl.dword(h+24),1u,128u);
        const float largest=float(p.columns*p.rows-1);
        properties(node,[&](unsigned type,Size at,Size width) {
            if(width==3) {
                if(type==392) p.start.color=mdl.vector(at);
                if(type==284) p.mid.color=mdl.vector(at);
                if(type==380) p.end.color=mdl.vector(at);
                return;
            }
            const auto f=mdl.number(at);
            switch(type) {
            case 80: p.end.alpha=f;break;
            case 84: p.start.alpha=f;break;
            case 88: p.rate=std::clamp(f,0.f,512.f);break;
            case 104: p.fps=std::clamp(f,0.f,240.f);break;
            case 108: p.last=static_cast<unsigned>(std::clamp(f,0.f,largest));break;
            case 112: p.first=static_cast<unsigned>(std::clamp(f,0.f,largest));break;
            case 120: p.life=std::clamp(f,0.f,60.f);break;
            case 124: p.gravity=std::clamp(f,-10.f,10.f)*9.81f;break;
            case 136: p.spin=f;break;
            case 140: p.randomVelocity=f;break;
            case 144: p.start.size=f;break;
            case 148: p.end.size=f;break;
            case 160: p.spread=f;break;
            case 168: p.velocity=f;break;
            case 172: p.width=.01f*f;break;
            case 176: p.height=.01f*f;break;
            case 180: if(render=="motion_blur") p.blur=std::clamp(f,0.f,.5f);break;
            case 216: p.mid.alpha=f;break;
            case 224: p.middle=std::clamp(f,0.f,1.f);break;
            case 232: p.mid.size=f;break;
            default:break;
            }
        });
        if(effectsOnly) {
            scene.emitters.push_back(std::move(p));
            require(scene.emitters.size()<=512,"Excessive visual-effect nodes");
            return;
        }
        // Actor effects such as swoop exhaust can start at zero rate.
        if(!p.single && ((p.rate<=0 && object<0) || p.life<=0)) return;
        if(p.single && p.life<=0) p.life=p.fps>0 ? (p.last+1.f)/p.fps : 1.f;
        if(p.life>0 && scene.emitters.size()<2048) scene.emitters.push_back(std::move(p));
    }

    void saber(Size h,const Transform& pose) {
        // The blade has two strips in the MDL, each followed by space
        // for a history of its motion. Only the current strips are solid.
        mdl.check(h,344);
        const Size n=mdl.word(h+304);
        if(!n || !mdl.dword(h+12) || !mdl.data[h+313]) return;
        require(n>=16 && !(n%2) && scene.vertices.size()+16<=3000000 &&
                scene.indices.size()+36<=12000000 && scene.sections.size()<65536,
                "Invalid blade geometry");
        const Size xyz=mdl.dword(h+332),uv=mdl.dword(h+336),normal=mdl.dword(h+340);
        mdl.check(xyz,n,12);mdl.check(uv,n,8);mdl.check(normal,n,12);
        Section section;
        section.start=static_cast<std::uint32_t>(scene.indices.size());
        section.object=object;section.count=36;
        section.base=mdl.name(h+88,32);
        for(Size side=0;side<2;++side) {
            const auto first=static_cast<std::uint32_t>(scene.vertices.size());
            for(Size k=0;k<8;++k) {
                const Size j=k+side*(n/2);
                scene.vertices.push_back(pose.point(mdl.vector(xyz+12*j)));
                scene.surfaces.push_back({pose.rotate(mdl.vector(normal+12*j)),
                    mdl.uv(uv+j*8),mdl.uv(uv+j*8+4),0,0});
            }
            for(unsigned k=0;k<3;++k) {
                const auto a=first+k;
                scene.indices.insert(scene.indices.end(),{a,a+4,a+5,a,a+5,a+1});
            }
        }
        scene.sections.push_back(std::move(section));
    }
    void mesh(Size h, const Transform& pose) {
        mdl.check(h,332);
        const Size count=mdl.word(h+304), faces=mdl.dword(h+12);
        if (!count || !faces || (proxy.empty() && !mdl.data[h+313])) return;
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
        const std::uint32_t mask=mdl.dword(h+256);
        const Size normal=mdl.dword(h+264),uv=mdl.dword(h+272),light=mdl.dword(h+276);
        const bool normals=stride && (mask&32) && normal!=0xffffffffu;
        const bool baseUv=stride && (mask&2) && uv!=0xffffffffu;
        const bool lightUv=stride && (mask&4) && light!=0xffffffffu;
        if(embedded && (normals || baseUv || lightUv)) {
            require(stride<=4096,"Invalid MDX stride");
            mdx.check(base,count,stride);
        }
        require((!normals || normal+12<=stride) && (!baseUv || uv+8<=stride) &&
                (!lightUv || light+8<=stride),"Invalid MDX normal or UV stride");
        Section part;
        part.start=static_cast<std::uint32_t>(scene.indices.size());
        part.object=object;
        part.fog=mdl.data[83]!=0;
        part.background=mdl.data[h+310]!=0;
        if(mdl.dword(h+232)) {
            part.scrollU=mdl.number(h+236);
            part.scrollV=mdl.number(h+240);
            part.jitter=mdl.number(h+244);
            part.jitterSpeed=mdl.number(h+248);
        }
        properties(h-80,[&](unsigned type,Size at,Size width) {
            if(type==132) part.opacity=std::clamp(mdl.number(at),0.f,1.f);
            if(type==100 && width==3) part.emission=mdl.vector(at);
        });
        part.tint=mdl.vector(h+60);
        if(squared(part.tint)<1.0e-5f) part.tint={1,1,1};
        // Character skins use alpha for polished surfaces as well as for
        // transparency. Honour the node's transparency hint so the solid
        // torso still writes depth when a separate cloth panel blends.
        part.solidSkin=object>=0 && hooks.character && mdl.dword(h+84)==0;
        if(baseUv) part.base=mdl.name(h+88,32);
        if(lightUv && mdl.data[h+308]) part.lightmap=mdl.name(h+120,32);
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
            const Size at=base+i*stride;
            Surface surface;
            if(normals) surface.normal=pose.rotate(mdx.vector(at+normal));
            if(baseUv) { surface.u=mdx.uv(at+uv); surface.v=mdx.uv(at+uv+4); }
            if(lightUv) { surface.lightU=mdx.uv(at+light); surface.lightV=mdx.uv(at+light+4); }
            scene.surfaces.push_back(surface);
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
        part.count=static_cast<std::uint32_t>(scene.indices.size())-part.start;
        if(part.count) {
            require(scene.sections.size()<65536,"Too many scene mesh sections");
            scene.sections.push_back(std::move(part));
        }
    }
    void node(Size at, const Transform& parent, unsigned depth) {
        require(at>=196 && depth<128 && visited.size()<32768 && visited.insert(at).second,
                "Invalid MDL node hierarchy");
        mdl.check(at,80);
        const auto pose=parent.child(mdl,at);
        const auto flags=mdl.word(at);
        const Size startMesh=scene.sections.size(),startLight=scene.lights.size(),startEffect=scene.emitters.size();
        if(proxy.empty() && (flags&4)) emitter(at,pose);
        if(proxy.empty() && (flags&2) && (object<0 || title)) light(at,pose);
        // Separate PC heads attach in the animated hierarchy's headhook space.
        if(object>=0 || !proxy.empty()) {
            const Size names=mdl.dword(184), n=mdl.dword(188), index=mdl.word(at+4);
            if(index<n) {
                const auto label=mdl.name(mdl.dword(names+index*4),32);
                if(!proxy.empty() && label==proxy && (flags&0x20)) mesh(at+80,pose);
                if(label=="headhook") hooks.head=pose;
                else if(label=="rhand") {hooks.right=pose; hooks.hasRight=true;}
                else if(label=="lhand") {hooks.left=pose; hooks.hasLeft=true;}
                else if(label=="gogglehook" || (label=="maskhook" && !hooks.hasMask)) {
                    hooks.mask=pose;hooks.hasMask=true;
                }
            }
        }
        // Include skinned actor surfaces in their rest pose. Room models keep
        // the original draw filter, excluding walkmeshes and effect geometry.
        if(!effectsOnly && proxy.empty() && (flags&0x20)) {
            if(object>=0 && (flags&0x800)) saber(at+80,pose);
            else if(!(flags&(object<0 ? 0x0ac0 : 0x0a80))) mesh(at+80,pose);
        }
        if(room || object>=0) {
            const RoomJoint joint{room,firstJoint+static_cast<std::uint32_t>(visited.size()-1)};
            if(!room || scene.roomMotions.at(room-1)->motion->animated(joint.node)) {
                if(scene.sections.size()>startMesh) scene.sections.back().joint=joint;
                if(scene.lights.size()>startLight) scene.lights.back().joint=joint;
                if(scene.emitters.size()>startEffect) scene.emitters.back().joint=joint;
            }
        }
        const Size children=mdl.dword(at+44), count=mdl.dword(at+48);
        require(count<=32768-visited.size(),"Too many MDL child nodes");
        if (count) mdl.check(children,count,4);
        for (Size i=0; i<count; ++i) node(mdl.dword(children+4*i),pose,depth+1);
    }
};

Attachments decode(Geometry& out, const Bytes& mdl, const Bytes& mdx, const Transform& root,
                 int object=-1, const std::string& replacement={},const std::string& proxy={},
                 std::uint32_t* cursor=nullptr) {
    const View file{mdl.data(),mdl.size()};
    file.check(0,12);
    const Size length=file.dword(4), vertices=file.dword(8);
    require(file.dword(0)==0 && length>=196 && length<=mdl.size()-12 && vertices<=mdx.size(),
            "Incomplete PC room model");
    const View body{mdl.data()+12,length}; // MDL offsets exclude the file header.
    require(body.dword(0)==4273776, "Expected a KOTOR I PC model");
    Model model{body,{mdx.data(),vertices ? vertices : mdx.size()},out,{},2000000,object};
    model.hooks.character=body.data[80]==4;
    const auto name=body.name(8,32);
    model.title=object>=0 && name=="mainmenu";
    model.mine=object>=0 && name.compare(0,4,"v_mn")==0;
    model.proxy=proxy;
    if(object<0 && proxy.empty() && body.dword(92)) {
        if(auto motion=load_room_motion(mdl)) {
            auto room=std::make_shared<RoomMotion>();
            room->name=body.name(8,32);
            room->origin=root.origin;
            room->motion=std::move(motion);
            for(const char* clip:{"animloop1","animloop2","animloop3","default","scriptloop01","ready_01"}) {
                if(room->motion->duration(clip)>=0) {room->pose.clip=clip;break;}
            }
            out.roomMotions.push_back(std::move(room));
            model.room=static_cast<std::uint32_t>(out.roomMotions.size());
        }
    }
    if(cursor) model.firstJoint=*cursor;
    const auto first=out.sections.size();
    model.node(body.dword(40),root,0);
    if(!replacement.empty()) {
        // The appearance table replaces the primary skin. Several droids
        // carry built-in weapons and probes whose materials belong to other
        // models. Preserve those UV layouts when changing paint schemes.
        std::map<std::string,Size> coverage;
        const std::string* primary=nullptr;
        Size most=0;
        for(Size i=first;i<out.sections.size();++i) {
            const auto& part=out.sections[i];
            if(part.base.empty()) continue;
            const auto count=(coverage[part.base]+=part.count);
            if(count>most) {most=count;primary=&part.base;}
        }
        if(primary && *primary!=replacement) {
            const auto original=*primary;
            for(Size i=first;i<out.sections.size();++i) {
                auto& base=out.sections[i].base;
                if(base==original) base=replacement;
            }
        }
    }
    if(cursor) *cursor+=static_cast<std::uint32_t>(model.visited.size());
    return model.hooks;
}

void resolve(Geometry& scene,TextureSource& source,Size start,const Geometry* existing=nullptr,
             std::set<std::string>* used=nullptr) {
    Size total=0;
    for(const auto& item:scene.textures) total+=item.second.pixels.size();
    std::set<std::string> missing;
    auto get=[&](const std::string& ref)->const Texture* {
        if(ref.empty() || missing.count(ref)) return nullptr;
        if(used) used->insert(ref);
        if(existing) {
            auto it=existing->textures.find(ref);
            if(it!=existing->textures.end()) return &it->second;
        }
        if(auto entry=scene.textures.find(ref);entry!=scene.textures.end()) return &entry->second;
        auto image=source.find(ref);
        if(!image.width) { missing.insert(ref); return nullptr; }
        total+=image.pixels.size();
        require(total<=384*1024*1024 && scene.textures.size()<8192,"Area texture limit exceeded");
        return &scene.textures.emplace(ref,std::move(image)).first->second;
    };
    for(Size i=start;i<scene.sections.size();++i) {
        const auto& part=scene.sections[i];
        if(auto image=get(part.base)) {
            get(image->environment);
            get(image->bump);
        }
        get(part.lightmap);
    }
    for(const auto& fx:scene.emitters) get(fx.texture);
}

std::shared_ptr<const Visibility> roomVisibility(const Resources& db,const std::string& layout,
                                                const std::vector<std::string>& names) {
    if(names.size()<3 || !db.has(layout,3001)) return {};
    const auto vis=db.read(layout,3001);
    if(vis.empty() || vis.size()>1024*1024) return {};
    std::map<std::string,std::uint32_t> ids;
    for(Size i=0;i<names.size();++i) ids.emplace(names[i],static_cast<std::uint32_t>(i+1));
    auto id=[&](std::string name) {
        for(auto& c:name) if(c>='A' && c<='Z') c=char(c+32);
        const auto found=ids.find(name);
        return found==ids.end()?0u:found->second;
    };
    std::vector<Visibility::Mask> lists(names.size()+1);
    std::istringstream in(std::string(vis.begin(),vis.end()));
    in.imbue(std::locale::classic());
    std::string label;
    while(in>>label) {
        unsigned count=0;
        if(!(in>>count) || count>512) return {};
        const auto row=id(label);
        if(row) lists[row].set(row);
        for(unsigned i=0;i<count;++i) {
            if(!(in>>label)) return {};
            if(row) lists[row].set(id(label));
        }
    }
    auto result=std::make_shared<Visibility>();
    Visibility::Mask always;
    always.set();
    for(const auto& [name,index]:ids) {
        if(!lists[index].any() || !db.has(name,2016)) continue;
        // WOKs hold world-space coordinates. Broad extents are deliberate:
        // overlapping rooms keep both sight lines through seams and stairs.
        const auto wok=db.read(name,2016);
        if(wok.size()<136 || std::memcmp(wok.data(),"BWM V1.0",8)!=0) continue;
        const View data{wok.data(),wok.size()};
        const Size count=data.dword(72),vertices=data.dword(76);
        if(!count || count>393216 || vertices<136 || vertices>wok.size() || count>(wok.size()-vertices)/12)
            continue;
        Visibility::Room room;
        room.index=index;
        room.lo=room.hi=data.vector(vertices);
        for(Size i=1;i<count;++i) {
            const auto p=data.vector(vertices+12*i);
            room.lo={std::min(room.lo.x,p.x),std::min(room.lo.y,p.y),std::min(room.lo.z,p.z)};
            room.hi={std::max(room.hi.x,p.x),std::max(room.hi.y,p.y),std::max(room.hi.z,p.z)};
        }
        room.hi.z+=2.5f;
        room.visible=lists[index];
        result->rooms.push_back(std::move(room));
        always.reset(index);
    }
    if(result->rooms.size()<2) return {};
    for(auto& room:result->rooms) room.visible|=always;
    return result;
}
} // namespace

std::vector<Position> collision_mesh(const Resources& db,const std::string& model,const std::string& label) {
    if(label.empty() || !db.has(model,2002) || !db.has(model,3008)) return {};
    Geometry g;
    decode(g,db.read(model,2002),db.read(model,3008),{},-1,{},label);
    std::vector<Position> triangles;
    triangles.reserve(g.indices.size());
    for(auto index:g.indices) triangles.push_back(g.vertices[index]);
    return triangles;
}
std::vector<Emitter> load_emitters(const Resources& db,const std::string& model) {
    if(model.empty() || !db.has(model,2002)) return {};
    auto bytes=db.read(model,2002);
    View file{bytes.data(),bytes.size()};
    file.check(0,12);
    const auto length=file.dword(4);
    file.check(12,length);
    View body{bytes.data()+12,length};
    require(body.dword(0)==4273776,"Expected a PC visual effect");
    Geometry g;
    Model parser{body,{nullptr,0},g,{},2000000,-1};
    parser.effectsOnly=true;
    parser.node(body.dword(40),{},0);
    return std::move(g.emitters);
}

struct SceneCache {
    using Key=std::array<std::string,7>;
    struct Entry {
        std::shared_ptr<const Geometry> model;
        Size bytes;
        std::uint64_t used;
    };
    std::map<Key,Entry> models;
    std::uint64_t clock=0;
    std::set<std::string> roomTextures,actorTextures;
    std::unique_ptr<TextureSource> source;
    const Resources* owner=nullptr;
    RoomCamera menu{};
    Size vertices,indices,sections,emitters,modelBytes=0;
    SceneCache(const Geometry& scene,const Resources& db)
        :source(std::make_unique<TextureSource>(db)),owner(&db),vertices(scene.vertices.size()),indices(scene.indices.size()),
         sections(scene.sections.size()),emitters(scene.emitters.size()) {
        for(const auto& item:scene.textures) roomTextures.insert(item.first);
    }
};

namespace {
RoomCamera modelCamera(const Resources& db,const std::string& model) {
    Size budget=16*1024*1024;
    const auto source=motion::load_hook(db,model,"camerahook",budget);
    Bone hook;
    require(motion::sample_hook(source,"",0,false,hook),"Missing menu camera");
    const auto& m=hook.m;
    RoomCamera camera{m[0][3],m[1][3],m[2][3]};
    camera.yaw=std::atan2(-m[0][2],-m[1][2]);
    camera.pitch=std::atan2(-m[2][2],std::hypot(m[0][2],m[1][2]));
    camera.fov=22.5f;
    camera.far_clip=64.f;
    return camera;
}
} // namespace

Geometry load_title_scene(const Resources& db) {
    Geometry scene;
    decode(scene,db.read("mainmenu",2002),db.read("mainmenu",3008),{},0);
    require(!scene.indices.empty(),"Empty main menu model");
    auto motion=load_motion(scene.animations,db,{"mainmenu","","",""});
    require(motion && motion->influences().size()==scene.vertices.size(),"Invalid main menu motion");
    scene.rigs.push_back({0,std::move(motion),"mainmenu",2.25f});
    scene.instances.emplace_back();
    scene.instances.front().clip="default";
    for(auto& section:scene.sections) {
        if(section.base=="loadscreen3") {
            // The original 4:3 card behind the title character covers the
            // viewport. Fit just this card as the viewport becomes wider.
            section.cockpit=true;
            section.background=true;
        }
    }
    scene.cache=std::make_shared<SceneCache>(scene,db);
    resolve(scene,*scene.cache->source,0);
    TextureSource gui(db,true);
    resolve(scene,gui,0);

    // This model contains its own camera, two key lights, environmental
    // geometry and a fully skinned character. Its camera hook is static.
    scene.cache->menu=modelCamera(db,"mainmenu");
    return scene;
}

RoomCamera title_camera(const Geometry& scene,float aspect) {
    require(scene.cache && !scene.rigs.empty() && scene.rigs.front().body=="mainmenu","Invalid title scene");
    auto camera=scene.cache->menu;
    if(aspect>0 && aspect<4.f/3.f)
        camera.fov=2*std::atan(std::tan(camera.fov*.00872664626f)*(4.f/3.f)/aspect)*57.2957795f;
    return camera;
}

Geometry load_chargen_scene(const Resources& db,int appearance) {
    Geometry scene;
    const auto actors=db.table("appearance"),heads=db.table("heads");
    require(appearance>=0 && static_cast<Size>(appearance)<actors.rows(),"Invalid character preview");
    const auto head=actors.integer(appearance,"normalhead",-1);
    require(head>=0 && static_cast<Size>(head)<heads.rows(),"Missing preview head");
    auto lower=[](std::string s) {
        for(auto& c:s) if(c>='A' && c<='Z') c=char(c+32);
        return s;
    };
    ModelSpec spec{lower(actors.get(appearance,"modelb")),lower(actors.get(appearance,"texb"))+"01",
                   lower(heads.get(head,"head")),""};
    // cgbody_light holds a mounting camera, three lights and two mist
    // emitters. Its MDX is empty and no walk surface is required.
    decode(scene,db.read("cgbody_light",2002),{},{});
    for(auto& light:scene.lights) light.brightness=.3f*std::sqrt(light.brightness);
    scene.cache=std::make_shared<SceneCache>(scene,db);
    scene.cache->menu=modelCamera(db,"cgbody_light");
    if(!scene.cache->source->has(spec.skin)) spec.skin.clear();
    resolve(scene,*scene.cache->source,0);
    for(const auto& entry:scene.textures) scene.cache->roomTextures.insert(entry.first);
    Instance actor;
    actor.yaw=1.5707963268f;
    actor.clip="pause1";
    append_model(scene,db,spec,std::move(actor));
    return scene;
}

RoomCamera chargen_camera(const Geometry& scene,float aspect,float center) {
    require(scene.cache && !scene.rigs.empty(),"Invalid preview scene");
    auto camera=scene.cache->menu;
    const auto height=std::clamp(scene.rigs[0].height,1.f,3.f);
    const auto distance=std::max(1.f,std::hypot(camera.x,camera.y));
    // Center on the class's animated body, with 15% headroom and enough
    // space for the boots. A lens shift keeps wide panels undistorted.
    camera.pitch=std::atan2(.56f*height-camera.z,distance);
    const auto frame=height*.625f*std::max(1.f,1.26f/std::max(.5f,aspect));
    camera.fov=2*std::atan(frame/distance)*57.2957795f;
    camera.offsetX=std::clamp(2*center-1,-.85f,.85f);
    return camera;
}

Geometry load_geometry(const Resources& db, std::string layout) {
    const auto lyt=db.read(layout,3000);
    require(lyt.size()<=1024*1024,"Oversized PC layout");
    std::istringstream input(std::string(lyt.begin(),lyt.end()));
    input.imbue(std::locale::classic());
    std::string token;
    while (input>>token && token!="roomcount") {}
    unsigned count=0;
    require((input>>count) && count && count<=512,"Invalid PC layout room count");
    Geometry scene;
    std::vector<std::string> names;
    for (unsigned i=0; i<count; ++i) {
        std::string name;
        Position origin;
        require((input>>name>>origin.x>>origin.y>>origin.z) && squared(origin)<=1.0e12f,
                "Invalid room placement in layout");
        if(name=="****") continue; // cinematic subset of a complete area
        try {
            Transform root;
            root.origin=origin;
            const auto prev=scene.roomMotions.size(),first=scene.sections.size();
            const auto emitted=scene.emitters.size();
            decode(scene,db.read(name,2002),db.read(name,3008),root);
            for(auto& c:name) if(c>='A' && c<='Z') c=char(c+32);
            names.push_back(name);
            if(scene.roomMotions.size()>prev) scene.roomMotions.back()->name=name;
            ++scene.rooms;
            for(Size j=first;j<scene.sections.size();++j)
                scene.sections[j].areaRoom=static_cast<std::uint32_t>(scene.rooms);
            for(Size j=emitted;j<scene.emitters.size();++j)
                scene.emitters[j].areaRoom=static_cast<std::uint32_t>(scene.rooms);
        } catch (const std::runtime_error& e) {
            throw std::runtime_error(name+": "+e.what());
        }
    }
    require(!scene.indices.empty(),"No visible room triangles in this layout");
    try {
        scene.visibility=roomVisibility(db,layout,names);
    } catch(const std::runtime_error&) {
        // Optional VIS rows must never remove rooms from a partial install.
        scene.visibility.reset();
    }
    scene.cache=std::make_shared<SceneCache>(scene,db);
    resolve(scene,*scene.cache->source,0);
    for(const auto& item:scene.textures) scene.cache->roomTextures.insert(item.first);
    return scene;
}

bool play_room(Geometry& scene,const std::string& room,int animation,float speed,bool loop) {
    if(animation<1 || animation>20 || speed<=0 || !std::isfinite(speed)) return false;
    auto name=room;
    for(auto& c:name) if(c>='A' && c<='Z') c=char(c+32);
    const auto clip=std::string(animation<10 ? "scriptloop0" : "scriptloop")+std::to_string(animation);
    bool found=false;
    for(auto& item:scene.roomMotions) {
        if(item->name!=name || item->motion->duration(clip)<0) continue;
        item->pose.clip=clip;
        item->pose.loop=loop;
        item->speed=std::min(speed,100.f);
        ++item->revision;
        found=true;
    }
    return found;
}


namespace {
using Models=std::vector<std::pair<ModelSpec,Instance>>;
std::shared_ptr<const Geometry> prototype(Geometry& scene,const Resources& db,const ModelSpec& spec) {
    auto& cache=*scene.cache;
    const SceneCache::Key key{spec.body,spec.skin,spec.head,spec.face,spec.rightHand,spec.leftHand,spec.mask};
    if(auto it=cache.models.find(key);it!=cache.models.end()) {
        it->second.used=++cache.clock;
        return it->second.model;
    }
    auto g=std::make_shared<Geometry>();
    std::uint32_t cursor=0;
    const auto add=[&](const std::string& name,const Transform& at,const std::string& skin) {
        return decode(*g,db.read(name,2002),db.read(name,3008),at,0,skin,{},&cursor);
    };
    const auto hook=add(spec.body,{},spec.skin);
    Attachments face;
    if(!spec.head.empty()) face=add(spec.head,hook.head,spec.face);
    // Use body and head height before attaching weapons.
    float height=0;
    for(const auto& p:g->vertices) height=std::max(height,p.z);
    const auto bodyVertices=g->vertices.size();
    if(hook.hasRight && !spec.rightHand.empty()) add(spec.rightHand,hook.right,{});
    if(hook.hasLeft && !spec.leftHand.empty()) add(spec.leftHand,hook.left,{});
    if(face.hasMask && !spec.mask.empty()) add(spec.mask,face.mask,{});
    // The first deadfall model consists solely of animated emitters.
    const bool mine=spec.body.compare(0,4,"v_mn")==0;
    auto motion=g->indices.empty() && !mine ? std::shared_ptr<const Motion>{} :
        load_motion(scene.animations,db,spec,mine ? &g->emitters : nullptr);
    require(!motion || motion->influences().size()==g->vertices.size(),"Rig does not match model");
    require(!motion || motion->jointCount()==cursor,"Rig does not match actor nodes");
    if(motion && motion->duration("cpause1")>=0) {
        // Some droids and four-legged creatures retract extended parts
        // in their idle clip. Frame that pose instead of the modelling pose.
        Instance idle;
        idle.clip="cpause1";
        MotionState state;
        std::vector<Bone> skin(motion->count());
        motion->sample(idle,0,state,skin.data());
        float visible=0;
        for(Size i=0;i<bodyVertices;++i) {
            const auto& weight=motion->influences()[i];
            float z=0;
            for(Size j=0;j<weight.weights.size();++j) if(weight.weights[j]>0)
                z+=weight.weights[j]*skin[weight.nodes[j]].point(g->vertices[i]).z;
            visible=std::max(visible,z);
        }
        if(visible>.1f && visible<=height*1.2f) height=visible;
    }
    const bool cockpit=spec.body.find("camera")!=std::string::npos;
    if(cockpit) for(auto& section:g->sections) {
        section.cockpit=true;
        section.fog=false;
    }
    g->rigs.push_back({0,std::move(motion),spec.body,height,hook.character && !cockpit});
    // Count reserved storage, including the motion bound to this outfit.
    // Keep recent swaps and recurring actors hot even after a long session.
    auto size=sizeof(Geometry)+g->vertices.capacity()*sizeof(Position)+g->surfaces.capacity()*sizeof(Surface)+
        g->indices.capacity()*sizeof(std::uint32_t)+g->sections.capacity()*sizeof(Section)+
        g->emitters.capacity()*sizeof(Emitter)+g->rigs.capacity()*sizeof(Geometry::Rig);
    if(const auto& rig=g->rigs.front().motion) size+=rig->buffer_bytes();
    for(const auto& e:g->emitters) if(e.activation) size+=e.activation->capacity()*sizeof(Emitter::Birth);
    constexpr Size limit=64*1024*1024;
    if(size<=limit) {
        while(cache.models.size()>=2048 || cache.modelBytes>limit-size) {
            auto oldest=std::min_element(cache.models.begin(),cache.models.end(),
                [](const auto& a,const auto& b){return a.second.used<b.second.used;});
            cache.modelBytes-=oldest->second.bytes;
            cache.models.erase(oldest);
        }
        cache.models.emplace(key,SceneCache::Entry{g,size,++cache.clock});
        cache.modelBytes+=size;
    }
    return g;
}
template<class T> void reserve(std::vector<T>& dst,Size start,Size count) {
    if(start+count>dst.capacity()) dst.reserve(start+count+std::min(count,Size(8192)));
}
template<class T> void join(std::vector<T>& dst,Size start,std::vector<T>& src) {
    dst.resize(start);
    dst.insert(dst.end(),std::make_move_iterator(src.begin()),std::make_move_iterator(src.end()));
}
void assemble(Geometry& scene,const Resources& db,const Models& models,bool replace) {
    require(scene.vertices.size()==scene.surfaces.size(),"Incomplete vertex attributes");
    if(!scene.cache) scene.cache=std::make_shared<SceneCache>(scene,db);
    auto& cache=*scene.cache;
    if(cache.owner!=&db) {
        cache.source=std::make_unique<TextureSource>(db);
        cache.owner=&db;
    }
    const Size vertices=replace?cache.vertices:scene.vertices.size();
    const Size indices=replace?cache.indices:scene.indices.size();
    const Size sections=replace?cache.sections:scene.sections.size();
    const Size emitters=replace?cache.emitters:scene.emitters.size();
    const Size objects=replace?0:scene.instances.size();
    require(models.size()<=2048 && objects<=2048-models.size(),"Too many actor instances");

    // Stage the actor suffix separately. An invalid equipment override cannot
    // remove the working scene or reset the current room/cinematic animation.
    Geometry next;
    std::vector<std::shared_ptr<const Geometry>> parts;
    Size nv=0,ni=0,ns=0,ne=0;
    for(const auto& entry:models) {
        auto g=prototype(scene,db,entry.first);
        nv+=g->vertices.size(); ni+=g->indices.size(); ns+=g->sections.size(); ne+=g->emitters.size();
        require(vertices+nv<=3000000 && indices+ni<=12000000 && sections+ns<=65536,
                "Scene geometry exceeds limits");
        parts.push_back(std::move(g));
    }
    next.vertices.reserve(nv);next.surfaces.reserve(nv);next.indices.reserve(ni);
    next.sections.reserve(ns);next.emitters.reserve(std::min(ne,Size(2048)));
    for(Size i=0;i<parts.size();++i) {
        const auto& part=*parts[i];
        const int id=static_cast<int>(objects+i);
        const auto base=static_cast<std::uint32_t>(vertices+next.vertices.size());
        const auto start=static_cast<std::uint32_t>(indices+next.indices.size());
        next.vertices.insert(next.vertices.end(),part.vertices.begin(),part.vertices.end());
        next.surfaces.insert(next.surfaces.end(),part.surfaces.begin(),part.surfaces.end());
        for(auto token:part.indices) next.indices.push_back(base+token);
        for(auto s:part.sections) {
            s.object=id;s.start+=start;
            next.sections.push_back(std::move(s));
        }
        for(auto e:part.emitters) {
            if(emitters+next.emitters.size()>=2048) break;
            e.object=id;
            next.emitters.push_back(std::move(e));
        }
        // Emitter-only placeables still occupy one script-addressable slot.
        auto rig=part.rigs.front();
        rig.first=base;
        next.rigs.push_back(std::move(rig));
        next.instances.push_back(models[i].second);
    }
    std::set<std::string> used;
    resolve(next,*cache.source,0,&scene,&used);
    // Swoop dashboards are 3D models but their gear prompt lives in the
    // GUI archive. Keep world textures and overrides first, and only open
    // the secondary archive for unresolved cockpit art.
    if(std::any_of(next.sections.begin(),next.sections.end(),[&](const Section& part){
        return part.cockpit && !part.base.empty() && !scene.textures.count(part.base) &&
               !next.textures.count(part.base);
    })) {
        TextureSource gui(db,true);
        resolve(next,gui,0,&scene,&used);
    }
    if(!replace) used.insert(cache.actorTextures.begin(),cache.actorTextures.end());
    for(const auto& key:cache.roomTextures) used.erase(key);
    Size bytes=0,count=0;
    for(const auto& tex:scene.textures) {
        if(cache.actorTextures.count(tex.first) && !used.count(tex.first)) continue;
        bytes+=tex.second.pixels.size();++count;
    }
    for(const auto& tex:next.textures) {bytes+=tex.second.pixels.size();++count;}
    require(bytes<=384*1024*1024 && count<=8192,"Area texture limit exceeded");

    reserve(scene.vertices,vertices,nv);reserve(scene.surfaces,vertices,nv);
    reserve(scene.indices,indices,ni);reserve(scene.sections,sections,ns);
    reserve(scene.emitters,emitters,next.emitters.size());
    reserve(scene.rigs,objects,models.size());reserve(scene.instances,objects,models.size());
    join(scene.vertices,vertices,next.vertices);join(scene.surfaces,vertices,next.surfaces);
    join(scene.indices,indices,next.indices);join(scene.sections,sections,next.sections);
    join(scene.emitters,emitters,next.emitters);join(scene.rigs,objects,next.rigs);
    join(scene.instances,objects,next.instances);
    for(const auto& key:cache.actorTextures) if(!used.count(key)) scene.textures.erase(key);
    scene.textures.merge(next.textures);
    cache.actorTextures=std::move(used);
}
} // namespace

void append_models(Geometry& scene,const Resources& db,const Models& models) {
    if(!models.empty()) assemble(scene,db,models,false);
}
void replace_models(Geometry& scene,const Resources& db,const Models& models) {
    assemble(scene,db,models,true);
}

void append_model(Geometry& scene,const Resources& db,const ModelSpec& model,Instance instance) {
    append_models(scene,db,{{model,instance}});
}
float model_height(const Geometry& scene,const std::vector<std::uint32_t>& actors,std::uint32_t actor) {
    auto it=std::find(actors.begin(),actors.end(),actor);
    const auto slot=static_cast<std::size_t>(it-actors.begin());
    if(it==actors.end() || slot>=scene.rigs.size() || scene.rigs[slot].height<.1f) return 1.8f;
    return std::clamp(scene.rigs[slot].height,.3f,8.f);
}
} // namespace k1
