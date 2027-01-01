// SPDX-License-Identifier: GPL-3.0-or-later
#include "movement.hpp"
#include "resources.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <stdexcept>

namespace k1 {
struct Footprint {
    struct Edge {Position a,b;};
    std::vector<Edge> boundary;
};
namespace {
using V=Position;
using Size=std::size_t;
using U=std::uint32_t;
constexpr float radius=.23f;
constexpr float tiny=.00001f;

V operator+(V a,V b) {return {a.x+b.x,a.y+b.y,a.z+b.z};}
V operator-(V a,V b) {return {a.x-b.x,a.y-b.y,a.z-b.z};}
V operator*(V a,float s) {return {a.x*s,a.y*s,a.z*s};}
float dot(V a,V b) {return a.x*b.x+a.y*b.y+a.z*b.z;}
float dot2(V a,V b) {return a.x*b.x+a.y*b.y;}
V cross(V a,V b) {return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
float length(V a) {return std::sqrt(dot(a,a));}
V rotate(V v,float yaw) {
    const float c=std::cos(yaw),s=std::sin(yaw);
    return {c*v.x+s*v.y,c*v.y-s*v.x,v.z};
}
bool valid(V a) {
    return std::abs(a.x)<=1.e6f && std::abs(a.y)<=1.e6f && std::abs(a.z)<=1.e6f;
}
void require(bool valid,const char* msg) {
    if(!valid) throw std::runtime_error(msg);
}
struct Box {
    V low{1.e9f,1.e9f,1.e9f}, high{-1.e9f,-1.e9f,-1.e9f};
    void add(V v) {
        low={std::min(low.x,v.x),std::min(low.y,v.y),std::min(low.z,v.z)};
        high={std::max(high.x,v.x),std::max(high.y,v.y),std::max(high.z,v.z)};
    }
    bool empty() const {return low.x>high.x;}
    float enter(V start,V direction,float end,float extent) const {
        float first=0,last=end;
        auto clip=[&](float p,float d,float lo,float hi) {
            lo-=extent; hi+=extent;
            if(std::abs(d)<1.e-8f) return p>=lo && p<=hi;
            auto a=(lo-p)/d,b=(hi-p)/d;
            if(b<a) std::swap(a,b);
            first=std::max(first,a); last=std::min(last,b);
            return first<=last;
        };
        return clip(start.x,direction.x,low.x,high.x) && clip(start.y,direction.y,low.y,high.y) &&
               clip(start.z,direction.z,low.z,high.z) ? first : end;
    }
};

struct Shape {
    Box box;
    std::shared_ptr<const Footprint> outline;
};
Shape from_bwm(const std::vector<std::uint8_t>& raw,const Box& visual,bool door) {
    require(raw.size()>=136 && std::memcmp(raw.data(),"BWM V1.0",8)==0,"Invalid object walkmesh");
    auto u=[&](Size off) {
        return U(raw[off])|(U(raw[off+1])<<8)|(U(raw[off+2])<<16)|(U(raw[off+3])<<24);
    };
    auto number=[&](Size off) {
        const auto bits=u(off);
        float x;
        std::memcpy(&x,&bits,4);
        return x;
    };
    const Size n=u(72),vertices=u(76),m=u(80),faces=u(84);
    if(!n && !m) return {}; // deliberately passable decoration
    require(!u(8) && n>=3 && n<65536 && m && m<65536 && vertices>=136 && faces>=136 &&
            vertices+n*12<=raw.size() && faces+m*12<=raw.size(),"Invalid object collision data");
    std::vector<V> points;
    Shape shape;
    for(Size i=0;i<n;++i) {
        Size at=vertices+i*12;
        const V p{number(at),number(at+4),number(at+8)};
        require(valid(p),"Invalid collision coordinate");
        shape.box.add(p);
        points.push_back(p);
    }
    // A PWK normally describes only the footprint on the floor. Use the
    // physical mesh height for camera occlusion. A DWK is a closed volume.
    if(shape.box.high.z-shape.box.low.z<.02f) {
        shape.box.low.z=std::min(0.f,shape.box.low.z);
        shape.box.high.z=std::max(shape.box.low.z+.1f,visual.empty()? .5f : visual.high.z);
    }
    std::map<std::pair<U,U>,unsigned> edges;
    for(Size i=0;i<m;++i) {
        const Size at=faces+i*12;
        const U a=u(at),b=u(at+4),c=u(at+8);
        require(a<n && b<n && c<n,"Invalid object collision triangle");
        if(!door) {
            ++edges[std::minmax(a,b)]; ++edges[std::minmax(b,c)]; ++edges[std::minmax(c,a)];
        }
    }
    if(!edges.empty()) {
        auto footprint=std::make_shared<Footprint>();
        const auto centre=(shape.box.low+shape.box.high)*.5f;
        for(const auto& item:edges) if(item.second==1) {
            V a=points[item.first.first]-centre,b=points[item.first.second]-centre;
            if(dot2(b-a,b-a)>1.e-10f) footprint->boundary.push_back({a,b});
        }
        if(footprint->boundary.size()>=3) shape.outline=footprint;
    }
    return shape;
}

// Signed planar distance and the direction of the shortest correction.
struct Contact {V normal;float distance;};
Contact sample(const Blocker& b,V point) {
    V p=rotate(point-b.origin,-b.yaw);
    p.z=0;
    V normal{};
    float distance=0;
    if(b.round) {
        const auto r=length(p);
        distance=r-b.halfWidth;
        normal=r>tiny ? p*(1/r) : V{1,0,0};
    } else if(b.shape) {
        float best=1.e30f;
        bool inside=false;
        for(const auto& edge:b.shape->boundary) {
            const auto a=edge.a,c=edge.b,v=c-a;
            const float t=std::clamp(dot2(p-a,v)/dot2(v,v),0.f,1.f);
            const auto diff=p-(a+v*t);
            const float d=dot2(diff,diff);
            if(d<best) {best=d; normal=diff;}
            if((a.y>p.y)!=(c.y>p.y) && p.x<a.x+(p.y-a.y)*v.x/v.y) inside=!inside;
        }
        distance=std::sqrt(best)*(inside ? -1.f : 1.f);
        normal.z=0;
        normal=std::abs(distance)>tiny ? normal*(1/distance) : V{1,0,0};
    } else {
        const auto diff=p-V{std::clamp(p.x,-b.halfWidth,b.halfWidth),
                            std::clamp(p.y,-b.halfDepth,b.halfDepth),0};
        distance=length(diff);
        if(distance>tiny) normal=diff*(1/distance);
        else {
            const auto x=std::abs(p.x)-b.halfWidth,y=std::abs(p.y)-b.halfDepth;
            distance=std::max(x,y);
            normal=x>y ? V{std::copysign(1.f,p.x),0,0} : V{0,std::copysign(1.f,p.y),0};
        }
    }
    return {rotate(normal,b.yaw),distance};
}

struct Triangle {
    V a,b,c,normal;
    V centre() const {return (a+b+c)*(1.f/3);}
    bool inside(V point) const {
        return dot(cross(b-a,point-a),normal)>=-tiny &&
               dot(cross(c-b,point-b),normal)>=-tiny &&
               dot(cross(a-c,point-c),normal)>=-tiny;
    }
};

struct Trace {
    V start,direction;
    float end,clearance;
    void cap(V p,V v,V edge,float l2) {
        // Distance to a vertex or infinite edge cylinder. Reject cylinder
        // roots outside the actual edge. Its endpoint spheres handle those.
        auto diff=start-p;
        if(l2>0) {
            diff=diff-edge*(dot(diff,edge)/l2);
            v=v-edge*(dot(v,edge)/l2);
        }
        const float A=dot(v,v),B=dot(diff,v),C=dot(diff,diff)-clearance*clearance;
        const float disc=B*B-A*C;
        if(A<1.e-10f || B>=0 || disc<0) return;
        const float t=std::max(0.f,(-B-std::sqrt(disc))/A);
        if(t>=end) return;
        if(l2>0) {
            const float along=dot(start+direction*t-p,edge);
            if(along<0 || along>l2) return;
        }
        end=t;
    }
    void hit(const Triangle& face) {
        const float gap=dot(start-face.a,face.normal);
        const float speed=dot(direction,face.normal);
        if(std::abs(gap)>clearance+end) return;
        if(std::abs(speed)>1.e-8f && speed*gap<=0) {
            const float target=std::copysign(clearance,gap);
            const float t=std::max(0.f,(target-gap)/speed);
            if(t<end && face.inside(start+direction*t-face.normal*target)) {
                end=t;
                if(clearance==0) return;
            }
        }
        if(clearance==0) return;
        auto edge=[&](V a,V b) {
            const auto v=b-a;
            cap(a,direction,{},0);
            cap(a,direction,v,dot(v,v));
        };
        edge(face.a,face.b); edge(face.b,face.c); edge(face.c,face.a);
    }
    void hit(const Blocker& b) {
        if(!b.valid() || b.round) return;
        const auto p=rotate(start-b.origin,-b.yaw), v=rotate(direction,-b.yaw);
        const Box box{{-b.halfWidth,-b.halfDepth,0},{b.halfWidth,b.halfDepth,b.height}};
        auto inside=[&](V a) {
            return std::abs(a.x)<=b.halfWidth && std::abs(a.y)<=b.halfDepth && a.z>=0 && a.z<=b.height;
        };
        // A target inside its own collision volume must still be usable.
        if(inside(p) || (!clearance && inside(p+v*end))) return;
        end=box.enter(p,v,end,clearance);
    }
};
} // namespace

struct RoomIndex {
    struct Node {Box box; Size first=0,count=0,next=0;};
    std::vector<Node> tree;
    std::vector<Triangle> tris;

    void build(Size first,Size end) {
        Box box;
        for(Size i=first;i<end;++i) {
            const auto& t=tris[i];
            box.add(t.a); box.add(t.b); box.add(t.c);
        }
        const Size node=tree.size();
        tree.push_back({box,first,end-first,0});
        if(end-first>8) {
            const Size mid=(first+end)/2;
            const auto span=box.high-box.low;
            auto axis=[&](V v) {return std::max(span.x,span.y)<span.z ? v.z : span.x>=span.y ? v.x : v.y;};
            std::nth_element(tris.begin()+first,tris.begin()+mid,tris.begin()+end,
                             [&](const Triangle& a,const Triangle& b){return axis(a.centre())<axis(b.centre());});
            build(first,mid); build(mid,end);
        }
        tree[node].next=tree.size();
    }
    void test(Trace& trace) const {
        for(Size i=0;i<tree.size() && trace.end>0;) {
            const auto& node=tree[i];
            if(node.box.enter(trace.start,trace.direction,trace.end,trace.clearance)>=trace.end) {
                i=node.next; continue;
            }
            if(node.count<=8) for(Size j=0;j<node.count;++j) trace.hit(tris[node.first+j]);
            ++i;
        }
    }
};

struct Movement::Index {
    std::weak_ptr<SceneCache> layout;
    std::shared_ptr<const RoomIndex> room;
    std::vector<Shape> shapes;
    std::map<std::string,Shape> barriers;
    void test(Trace& trace) const {room->test(trace);}
};

void Movement::rebuild(const Geometry& scene,const Resources* db) {
    auto index=std::make_shared<Index>();
    const bool same=scene.cache && index_ && index_->layout.lock()==scene.cache;
    index->layout=scene.cache;
    auto room=same ? nullptr : std::make_shared<RoomIndex>();
    if(same) {
        index->room=index_->room;
        index->barriers=index_->barriers;
    } else index->room=room;
    require(scene.indices.size()<=12000000 && scene.indices.size()%3==0,"Invalid collision geometry");
    index->shapes.resize(scene.instances.size());
    auto add=[&](Size start,Size count,int object) {
        require(start<=scene.indices.size() && count<=scene.indices.size()-start &&
                count%3==0 && (object<0 || Size(object)<scene.instances.size()),"Invalid collision section");
        if(object<0 && same) return;
        for(Size i=start;i<start+count;i+=3) {
            const auto a=scene.vertices.at(scene.indices[i]),b=scene.vertices.at(scene.indices[i+1]),
                       c=scene.vertices.at(scene.indices[i+2]);
            require(valid(a) && valid(b) && valid(c),"Invalid collision vertex");
            if(object>=0) {
                auto& box=index->shapes[Size(object)].box;
                box.add(a);box.add(b);box.add(c);
                continue;
            }
            const auto normal=cross(b-a,c-a);
            const float size=length(normal);
            if(size>1.e-8f) room->tris.push_back({a,b,c,normal*(1/size)});
        }
    };
    if(scene.sections.empty()) add(0,scene.indices.size(),-1);
    for(const auto& part:scene.sections) {
        if(same && part.object<0) continue;
        if(part.opacity<=0 || (part.object<0 && part.background)) continue;
        const auto it=scene.textures.find(part.base);
        if(part.object<0 && it!=scene.textures.end() &&
           (it->second.blend==Blend::Add || it->second.decal)) continue;
        add(part.start,part.count,part.object);
    }
    if(room && !room->tris.empty()) room->build(0,room->tris.size());
    if(db) for(Size i=0;i<scene.rigs.size() && i<index->shapes.size();++i) {
        const auto& name=scene.rigs[i].body;
        auto& shape=index->shapes[i];
        auto found=index->barriers.find(name);
        if(found!=index->barriers.end()) {
            shape=found->second;
            continue;
        }
        if(!name.empty() && name.size()<16 && db->has(name+"0",2052))
            shape=from_bwm(db->read(name+"0",2052),shape.box,true);
        else if(db->has(name,2053)) shape=from_bwm(db->read(name,2053),shape.box,false);
        else continue;
        index->barriers.emplace(name,shape);
    }
    index_=std::move(index);
    blockers.clear();
}

Blocker Movement::obstacle(const Geometry& scene,std::size_t object,bool round) const {
    const auto& pose=scene.instances.at(object);
    Blocker result;
    result.origin=pose.origin;
    result.origin.z+=pose.lift;
    result.yaw=pose.yaw;
    result.round=round;
    if(!pose.visible || !index_ || object>=index_->shapes.size() || index_->shapes[object].box.empty()) {
        result.height=0; return result;
    }
    const auto& shape=index_->shapes[object];
    const auto& box=shape.box;
    const auto span=box.high-box.low;
    result.height=span.z;
    if(round) {
        result.halfWidth=result.halfDepth=std::clamp(std::min(span.x,span.y)*.42f,.21f,.52f);
    } else {
        const auto centre=(box.low+box.high)*.5f;
        result.origin=result.origin+rotate({centre.x,centre.y,box.low.z},pose.yaw);
        result.halfWidth=span.x*.5f;
        result.halfDepth=span.y*.5f;
        result.shape=shape.outline;
    }
    return result;
}

bool Movement::move(const WalkMesh& walk,Position& feet,float dx,float dy) const {
    if(blockers.empty()) return walk.move(feet,dx,dy);
    const auto distance=std::hypot(dx,dy);
    if(!(distance>0 && distance<=32 && valid(feet))) return false;
    const int n=static_cast<int>(std::ceil(distance/.04f));
    auto candidate=feet;
    for(int i=0;i<n;++i) {
        const auto before=candidate;
        if(!walk.move(candidate,dx/float(n),dy/float(n))) continue;
        for(int pass=0;pass<6;++pass) {
            bool hit=false;
            for(const auto& b:blockers) {
                if(!b.valid() || candidate.z+1.65f<=b.origin.z || candidate.z>=b.origin.z+b.height) continue;
                const auto extent=b.halfWidth+b.halfDepth+radius;
                if(std::abs(candidate.x-b.origin.x)>extent || std::abs(candidate.y-b.origin.y)>extent) continue;
                auto contact=sample(b,candidate);
                if(contact.distance>=radius-tiny) continue;
                const float old=sample(b,before).distance;
                // Scripted party spawns can overlap. Permit escape while
                // blocking any displacement further into the other actor.
                if(old<radius-tiny && old<=contact.distance+tiny) continue;
                const auto correction=contact.normal*(std::min(radius,old)-contact.distance+.0001f);
                auto revised=before;
                if(!walk.move(revised,candidate.x-before.x+correction.x,candidate.y-before.y+correction.y)) {
                    candidate=before; hit=false; break;
                }
                candidate=revised; hit=true; break;
            }
            if(!hit) break;
            if(pass==5) candidate=before;
        }
    }
    if(candidate.x==feet.x && candidate.y==feet.y) return false;
    feet=candidate;
    return true;
}

Position Movement::camera(Position focus,Position desired,float clearance) const {
    const auto delta=desired-focus;
    const float distance=length(delta);
    if(!valid(focus) || !valid(desired) || !std::isfinite(clearance) || distance<tiny) return focus;
    Trace trace{focus,delta*(1/distance),distance,std::clamp(clearance,0.f,1.f)};
    for(const auto& b:blockers) trace.hit(b);
    if(index_) index_->test(trace);
    return trace.end<distance ? focus+trace.direction*std::max(0.f,trace.end-.01f) : desired;
}

CameraFrame Movement::follow(const Geometry& scene,Position feet,float height,float yaw,float pitch) const {
    const auto& style=scene.environment;
    const auto focus=feet+V{0,0,style.height+.5f*height};
    const float reach=std::max(style.distance,.72f*height);
    const auto direction=V{std::sin(yaw)*std::cos(pitch),std::cos(yaw)*std::cos(pitch),std::sin(pitch)};
    return {camera(focus,focus-direction*reach,.16f),yaw,pitch};
}

CameraFrame Movement::portrait(Position feet,float height,float facing) const {
    const auto focus=feet+V{0,0,.82f*height};
    const float reach=std::clamp(.76f*height,.7f,4.5f);
    V eye=focus;
    float best=-1;
    // Try both shoulders before accepting a close crop. Every candidate
    // uses the same wall trace, even when the speaking actor is in a corner.
    for(float offset:{.24f,-.24f,.59f,-.59f,.95f,-.95f,1.4f,-1.4f,2.f,-2.f,3.141593f}) {
        const auto v=V{std::sin(facing+offset),std::cos(facing+offset),.065f};
        const auto point=camera(focus,focus+v*reach,.12f);
        const auto distance=length(point-focus);
        const float score=distance/reach-.07f*std::abs(offset);
        if(score>best) {best=score;eye=point;}
        if(distance>=reach*.98f) break;
    }
    const auto delta=focus-eye;
    return {eye,std::atan2(delta.x,delta.y),std::atan2(delta.z,std::hypot(delta.x,delta.y))};
}

CameraFrame Movement::observer(Position marker,Position feet,float height,float facing) const {
    // Invisible conversation placeables have their origin on the floor.
    // Look from the authored marker toward the moving listener. Recheck the
    // sightline as animated doors open between them.
    const auto desired=marker+V{0,0,1.5f};
    const auto horizontal=std::hypot(marker.x-feet.x,marker.y-feet.y);
    if(horizontal<.6f || horizontal>20.f) return portrait(feet,height,facing);
    const float fraction=std::clamp(.85f-.075f*horizontal,.57f,.82f);
    const auto focus=feet+V{0,0,height*fraction};
    const auto eye=camera(focus,desired,.14f);
    const auto delta=focus-eye;
    const auto distance=std::hypot(delta.x,delta.y);
    if(distance<.55f || std::abs(delta.z)>distance*1.5f) return portrait(feet,height,facing);
    return {eye,std::atan2(delta.x,delta.y),std::atan2(delta.z,distance)};
}

bool Movement::visible(Position from,Position to) const {
    if(!valid(from) || !valid(to)) return false;
    const float distance=length(to-from);
    if(distance<tiny) return true;
    Trace trace{from,(to-from)*(1/distance),distance,0};
    if(index_) index_->test(trace);
    for(const auto& b:blockers) trace.hit(b);
    return trace.end>=distance-.01f;
}
} // namespace k1
