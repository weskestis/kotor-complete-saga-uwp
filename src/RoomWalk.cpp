// SPDX-License-Identifier: GPL-3.0-or-later
#include "RoomWalk.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace saga {
namespace {
constexpr float radius=0.23f, stepHeight=0.32f;
constexpr std::size_t maxFaces=131072;
constexpr double seam=0.0005; // half a millimetre, well below the collision radius

bool valid(Vec3 v) {
    return std::abs(v.x)<=100000 && std::abs(v.y)<=100000 && std::abs(v.z)<=100000;
}
Vec3 delta(Vec3 a,Vec3 b) {return {a.x-b.x,a.y-b.y,a.z-b.z};}
Vec3 mix(Vec3 a,Vec3 b,double t) {
    return {float(a.x+(b.x-a.x)*t),float(a.y+(b.y-a.y)*t),float(a.z+(b.z-a.z)*t)};
}
double dot(Vec3 a,Vec3 b) {return double(a.x)*b.x+double(a.y)*b.y;}
double cross(Vec3 a,Vec3 b) {return double(a.x)*b.y-double(a.y)*b.x;}
double area(const WalkTriangle& f) {return cross(delta(f.b,f.a),delta(f.c,f.a));}
bool floorSlope(const WalkTriangle& f) {
    const auto u=delta(f.b,f.a),v=delta(f.c,f.a);
    const double nx=double(u.y)*v.z-double(u.z)*v.y;
    const double ny=double(u.z)*v.x-double(u.x)*v.z;
    const double nz=cross(u,v);
    // Absolute slope permits either face winding. Exclude walls and degenerates.
    return std::abs(nz)>1e-7 && nz*nz>=nx*nx+ny*ny;
}
bool walkable(std::uint32_t material) {
    // Standard K1 and K2 surfacemat.2da IDs as listed in PyKotor's
    // SurfaceMaterial. Unknown and custom materials default to blocked.
    return material==1 || (material>=3 && material<=6) ||
           (material>=9 && material<=14) || material==18 || material==30;
}
}

std::vector<WalkTriangle> decodeWalkmesh(const std::vector<std::uint8_t>& wok,Vec3* low,Vec3* high) {
    // BWM V1.0 PC area files. Cross-checked with reone's BwmReader and
    // PyKotor's BWMBinaryReader. Rebuild adjacency from the floor itself.
    constexpr std::size_t header=136;
    if(wok.size()<header || std::memcmp(wok.data(),"BWM V1.0",8)!=0)
        throw std::runtime_error("Expected a PC BWM V1.0 walkmesh");
    auto word=[&](std::size_t pos) {
        return std::uint32_t(wok[pos]) | (std::uint32_t(wok[pos+1])<<8) |
               (std::uint32_t(wok[pos+2])<<16) | (std::uint32_t(wok[pos+3])<<24);
    };
    if(word(8)!=1)throw std::runtime_error("Expected a room WOK, not an object walkmesh");
    const auto nv=word(72),nf=word(80);
    if(nv<3 || nv>3*maxFaces || !nf || nf>maxFaces)
        throw std::runtime_error("Empty or oversized WOK");
    const std::size_t verts=word(76),faces=word(84),materials=word(88);
    auto check=[&](std::size_t start,std::size_t bytes) {
        if(start<header || start>wok.size() || bytes>wok.size()-start)
            throw std::runtime_error("Truncated WOK table");
    };
    check(verts,nv*12);check(faces,nf*12);check(materials,nf*4);
    if((verts<faces+nf*12 && faces<verts+nv*12) ||
       (verts<materials+nf*4 && materials<verts+nv*12) ||
       (faces<materials+nf*4 && materials<faces+nf*12))
        throw std::runtime_error("Overlapping WOK tables");

    auto number=[&](std::size_t offset) {
        const auto raw=word(offset);
        float v;
        static_assert(sizeof(v)==sizeof(raw),"Float32 required");
        std::memcpy(&v,&raw,sizeof(v));
        return v;
    };
    std::vector<Vec3> points(nv);
    Vec3 lo{},hi{};
    for(std::size_t i=0;i<nv;++i) {
        const auto off=verts+12*i;
        const Vec3 v{number(off),number(off+4),number(off+8)};
        if(!valid(v))throw std::runtime_error("Invalid WOK vertex");
        points[i]=v;
        if(!i)lo=hi=v;
        lo={std::min(lo.x,v.x),std::min(lo.y,v.y),std::min(lo.z,v.z)};
        hi={std::max(hi.x,v.x),std::max(hi.y,v.y),std::max(hi.z,v.z)};
    }
    std::vector<WalkTriangle> result;
    result.reserve(nf);
    for(std::size_t i=0;i<nf;++i) {
        const auto off=faces+12*i;
        const auto a=word(off),b=word(off+4),c=word(off+8);
        if(a>=nv || b>=nv || c>=nv)throw std::runtime_error("Invalid WOK face index");
        const WalkTriangle face{points[a],points[b],points[c]};
        if(walkable(word(materials+4*i)) && floorSlope(face))result.push_back(face);
    }
    if(result.empty())throw std::runtime_error("No walkable floor in WOK");
    if(low)*low=lo;
    if(high)*high=hi;
    return result;
}

namespace {
struct Edge {Vec3 a,b;};
struct Face {
    WalkTriangle t;
    std::size_t firstWall{}, endWall{};
    bool starting{};
};
struct Bounds {
    float x0,y0,x1,y1;
    bool overlaps(Bounds b) const {
        return x0<=b.x1 && x1>=b.x0 && y0<=b.y1 && y1>=b.y0;
    }
    void include(Vec3 p) {
        x0=std::min(x0,p.x);x1=std::max(x1,p.x);
        y0=std::min(y0,p.y);y1=std::max(y1,p.y);
    }
};
Bounds around(Vec3 p,float r) {return {p.x-r,p.y-r,p.x+r,p.y+r};}
Vec3 centre(const WalkTriangle& t) {
    return {(t.a.x+t.b.x+t.c.x)/3,(t.a.y+t.b.y+t.c.y)/3,(t.a.z+t.b.z+t.c.z)/3};
}
struct Node {
    Bounds box;
    std::size_t first,end,next;
};
}

struct RoomWalker::Mesh {
    std::vector<Face> faces;
    std::vector<Edge> walls;
    std::vector<Node> nodes;
    Vec3 spawn{};
    float spawnYaw{};
    static constexpr std::size_t leafLimit=8;

    // Median-split XY bounds. "next" skips an entire subtree, so movement
    // requires neither per-frame allocations nor a scan of every WOK triangle.
    void partition(std::size_t first,std::size_t end) {
        auto box=around(faces[first].t.a,0);
        for(auto i=first;i<end;++i) {
            const auto& t=faces[i].t;
            box.include(t.a);box.include(t.b);box.include(t.c);
        }
        const auto node=nodes.size();
        nodes.push_back({box,first,end,0});
        if(end-first>leafLimit) {
            const bool splitX=box.x1-box.x0>box.y1-box.y0;
            const auto mid=first+(end-first)/2;
            std::nth_element(faces.begin()+first,faces.begin()+mid,faces.begin()+end,
                [splitX](const Face& a,const Face& b) {
                    const auto u=centre(a.t),v=centre(b.t);
                    return splitX?u.x<v.x:u.y<v.y;
                });
            partition(first,mid);partition(mid,end);
        }
        nodes[node].next=nodes.size();
    }
    template<class Visit> void query(Bounds region,Visit fn) const {
        for(std::size_t i=0;i<nodes.size();) {
            const auto& n=nodes[i];
            if(!n.box.overlaps(region)){i=n.next;continue;}
            if(n.end-n.first<=leafLimit)
                for(auto j=n.first;j<n.end;++j)fn(faces[j]);
            ++i;
        }
    }

    // Remove portions shared by an oppositely directed walkable edge.
    // Matching intervals also handles steps and one long edge meeting
    // several shorter neighbours, without creating invisible barriers.
    void addBoundary(Vec3 a,Vec3 b,std::size_t& budget,bool starting,std::vector<Vec3>& openings) {
        const auto ab=delta(b,a);
        const double length2=dot(ab,ab),tol=std::sqrt(length2)*seam;
        std::vector<std::pair<double,double>> shared;
        auto adjacent=[&](Vec3 u,Vec3 v,bool otherRoom) {
            const auto au=delta(u,a),av=delta(v,a);
            if(std::abs(cross(ab,au))>tol || std::abs(cross(ab,av))>tol)return;
            const double from=dot(ab,av)/length2,to=dot(ab,au)/length2;
            const double lo=std::max(0.0,from),hi=std::min(1.0,to);
            if(hi<=lo)return;
            for(double t:{lo,hi})
                if(std::abs(mix(a,b,t).z-mix(v,u,(t-from)/(to-from)).z)>stepHeight)return;
            shared.emplace_back(lo,hi);
            if(otherRoom && openings.size()<1024 && (hi-lo)*(hi-lo)*length2>4*radius*radius)
                openings.push_back(mix(a,b,(lo+hi)*.5));
        };
        auto box=around(a,0.001f);box.include(b);
        box.x0-=0.001f;box.y0-=0.001f;box.x1+=0.001f;box.y1+=0.001f;
        query(box,[&](const Face& f) {
            if(!budget--)throw std::runtime_error("Walkmesh has too many overlapping faces");
            const auto& t=f.t;
            const bool join=starting && !f.starting;
            adjacent(t.a,t.b,join);adjacent(t.b,t.c,join);adjacent(t.c,t.a,join);
        });
        std::sort(shared.begin(),shared.end());
        double start=0;
        auto emit=[&](double end) {
            if((end-start)*length2>tol) {
                if(walls.size()>=6*maxFaces)throw std::runtime_error("Walkmesh too complex");
                walls.push_back({mix(a,b,start),mix(a,b,end)});
            }
        };
        for(const auto& range:shared){emit(range.first);start=std::max(start,range.second);}
        emit(1);
    }

    bool ground(Vec3& p) const {
        float best=stepHeight+0.001f;
        float height=p.z;
        bool found=false;
        query(around(p,0.0001f),[&](const Face& f) {
            const auto& t=f.t;
            const auto v=delta(p,t.a),ab=delta(t.b,t.a),ac=delta(t.c,t.a);
            const auto det=cross(ab,ac),u=cross(v,ac)/det,w=cross(ab,v)/det;
            if(u< -1e-6 || w< -1e-6 || u+w>1.000001)return;
            const float z=float(t.a.z+ab.z*u+ac.z*w);
            const float dz=std::abs(z-p.z);
            if(dz<=best){best=dz;height=z;found=true;}
        });
        p.z=height;
        return found;
    }

    // Project the player's horizontal disc out of its deepest contact.
    // Retain the tangential component so diagonal movement slides along walls.
    bool contact(Vec3& p,float margin=0) const {
        const auto extent=radius+margin;
        double nearest=double(extent)*extent;
        Vec3 correction{};
        bool blocked=false;
        query(around(p,extent),[&](const Face& f) {
            for(auto i=f.firstWall;i<f.endWall;++i) {
                const auto& edge=walls[i];
                const auto ab=delta(edge.b,edge.a);
                const double l2=dot(ab,ab);
                if(l2<=0)continue;
                const auto closest=mix(edge.a,edge.b,std::clamp(dot(delta(p,edge.a),ab)/l2,0.0,1.0));
                if(std::abs(closest.z-p.z)>stepHeight+radius)continue;
                const auto diff=delta(p,closest);
                const double dist2=dot(diff,diff);
                if(dist2>=nearest)continue;
                blocked=true;nearest=dist2;
                const float factor=float((extent+0.0001)/std::sqrt(std::max(1e-15,dist2))-1.0);
                correction={diff.x*factor,diff.y*factor,0};
            }
        });
        p.x+=correction.x;p.y+=correction.y;
        return blocked;
    }
    void move(Vec3& feet,float dx,float dy) const {
        auto p=feet;
        p.x+=dx;p.y+=dy;
        for(int i=0;i<6;++i) {
            p.z=feet.z;
            if(!ground(p))return;
            if(!contact(p)){feet=p;return;}
        }
    }

    explicit Mesh(const std::vector<WalkTriangle>& walk,std::size_t startingFaces) {
        if(walk.size()>maxFaces)throw std::runtime_error("Too many floor triangles");
        std::size_t index=0;
        for(auto t:walk) {
            const bool starting=index++<startingFaces;
            if(!valid(t.a)||!valid(t.b)||!valid(t.c))throw std::runtime_error("Invalid floor vertex");
            if(!floorSlope(t))continue;
            if(area(t)<0)std::swap(t.b,t.c);
            faces.push_back({t,0,0,starting});
        }
        if(faces.empty())throw std::runtime_error("Room has no usable floor");
        const auto preferred=faces.front().t;
        partition(0,faces.size());
        std::size_t budget=32000000;
        std::vector<Vec3> openings;
        for(auto& f:faces) {
            f.firstWall=walls.size();
            const auto& t=f.t;
            addBoundary(t.a,t.b,budget,f.starting,openings);
            addBoundary(t.b,t.c,budget,f.starting,openings);
            addBoundary(t.c,t.a,budget,f.starting,openings);
            f.endWall=walls.size();
        }
        auto place=[&](Vec3 p) {
            if(!ground(p) || contact(p))return false;
            spawn=p;
            // Aim at the closest walkable exit in a multi-room layout.
            double best=1e20;
            for(const auto& opening:openings) {
                const auto d=delta(opening,p);
                const auto distance=dot(d,d);
                if(distance>.01 && distance<best) {
                    best=distance;
                    spawnYaw=std::atan2(d.x,d.y);
                }
            }
            return true;
        };
        if(area(preferred)>0.3 && place(centre(preferred)))return;
        std::vector<std::size_t> rank(faces.size());
        std::iota(rank.begin(),rank.end(),std::size_t{0});
        const auto n=std::min<std::size_t>(rank.size(),256);
        std::partial_sort(rank.begin(),rank.begin()+n,rank.end(),[&](auto a,auto b){
            if(faces[a].starting!=faces[b].starting)return faces[a].starting;
            return area(faces[a].t)>area(faces[b].t);
        });
        for(std::size_t i=0;i<n;++i) {
            const auto& t=faces[rank[i]].t;
            if(place(centre(t)))return;
            for(auto p:{mix(t.a,t.b,0.5),mix(t.b,t.c,0.5),mix(t.c,t.a,0.5)})
                if(place(p))return;
        }
        throw std::runtime_error("No clear starting point on this floor");
    }
};

void RoomWalker::reset(const std::vector<WalkTriangle>& walk,std::size_t startingFaces) {
    mesh_=std::make_shared<Mesh>(walk,startingFaces);
    restart();
}
void RoomWalker::restart() noexcept {
    feet_=mesh_?mesh_->spawn:Vec3{};
    yaw_=mesh_?mesh_->spawnYaw:0.f;
    pitch_=0;
}
bool RoomWalker::settle(Vec3& point,float margin,bool slide) const noexcept {
    if(!mesh_ || !valid(point))return false;
    auto p=point;
    for(int attempt=0;attempt<(slide?6:1);++attempt) {
        if(!mesh_->ground(p))return false;
        if(!mesh_->contact(p,margin)) {point=p;return true;}
    }
    return false;
}
bool RoomWalker::place(Vec3 feet,float yaw,float pitch) noexcept {
    if(!std::isfinite(yaw) || !std::isfinite(pitch) || !settle(feet,0,false))return false;
    feet_=feet;
    yaw_=std::remainder(yaw,6.28318530718f);
    pitch_=std::clamp(pitch,-1.35f,1.35f);
    return true;
}
// Project an off-floor target onto nearby perimeter segments, then move a
// player radius inward. Wall edges follow counterclockwise face winding.
Vec3 RoomWalker::approach(Vec3 target,Vec3 seed) const noexcept {
    auto metric=[&](Vec3 p) {
        const auto d=delta(p,target);
        return dot(d,d)+double(d.z)*d.z;
    };
    auto best=seed;
    auto distance=metric(seed);
    mesh_->query(around(seed,1.f),[&](const Face& f) {
        for(auto i=f.firstWall;i<f.endWall;++i) {
            const auto& edge=mesh_->walls[i];
            const auto d=delta(edge.b,edge.a);
            const auto length2=dot(d,d);
            if(length2<=0)continue;
            const auto offset=(radius+.0001)/std::sqrt(length2);
            auto p=mix(edge.a,edge.b,std::clamp(dot(delta(target,edge.a),d)/length2,0.,1.));
            p.x-=float(d.y*offset);p.y+=float(d.x*offset);
            if(!settle(p,0,true) || metric(p)>=distance || !trace(seed,p))continue;
            best=p;distance=metric(p);
        }
    });
    return best;
}
// Check navigation links against the exact same floor, step and wall index as
// player movement. The extra six millimetres between samples cover a chord
// 10 cm long grazing a wall corner. Endpoints may be existing player positions.
bool RoomWalker::trace(Vec3 from,Vec3 to) const noexcept {
    const auto d=delta(to,from);
    const int count=std::max(1,int(std::ceil(std::sqrt(dot(d,d))*10)));
    auto p=from;
    for(int i=1;i<=count;++i) {
        const auto next=mix(from,to,double(i)/count);
        p.x=next.x;p.y=next.y;
        if(!settle(p,i<count ? .006f : 0.f,false))return false;
        // Retain waypoints on ramps instead of cutting through the floor.
        if(std::abs(next.z-p.z)>.10f && i<count && count>12)return false;
    }
    return std::abs(to.z-p.z)<.01f;
}
void RoomWalker::step(float seconds,float strafe,float forward,float lookX,float lookY,bool sprint) {
    if(!mesh_ || !(seconds>0) || !std::isfinite(seconds))return;
    auto axis=[](float v){return std::isfinite(v)?std::clamp(v,-1.0f,1.0f):0.0f;};
    strafe=axis(strafe);forward=axis(forward);
    const float scale=1.0f/std::max(1.0f,std::sqrt(strafe*strafe+forward*forward));
    const float turn=axis(lookX)*2.55f;
    // Avoid a long teleport after suspend. At most 4.2 cm of travel per
    // substep, substantially smaller than the disc radius even at a sprint.
    seconds=std::min(seconds,0.1f);
    const int count=std::max(1,int(std::ceil(seconds*120)));
    const float dt=seconds/float(count);
    const float distance=(sprint?5.0f:3.0f)*dt*scale;
    pitch_=std::clamp(pitch_+axis(lookY)*seconds*1.85f,-1.35f,1.35f);
    for(int i=0;i<count;++i) {
        const float mid=yaw_+turn*dt*0.5f;
        yaw_=std::remainder(yaw_+turn*dt,6.28318530718f);
        if(strafe==0 && forward==0)continue;
        const float c=std::cos(mid),s=std::sin(mid);
        mesh_->move(feet_,distance*(strafe*c+forward*s),distance*(forward*c-strafe*s));
    }
}
}
