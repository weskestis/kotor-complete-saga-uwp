// SPDX-License-Identifier: GPL-3.0-or-later
// Adapted from src/RoomWalk.cpp at 85cb0bb. The layout chooses the WOKs,
// but each area WOK already holds world-space XYZ. Never apply room origin twice.
#include "walk.hpp"
#include "resources.hpp"
#include <sstream>
#include <locale>
#include <set>
#include <unordered_map>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace k1 {
namespace {
using Vec3 = Position;
struct WalkTriangle { Vec3 a,b,c; int material; };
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
    // Both windings occur. Preserve short bevels on walkable steps even
    // when the bevel itself is steeper than a ramp. Never admit a vertical face.
    const float rise=std::max({f.a.z,f.b.z,f.c.z})-std::min({f.a.z,f.b.z,f.c.z});
    return std::abs(nz)>1e-7 && (rise<=stepHeight || nz*nz>=nx*nx+ny*ny);
}
bool walkable(std::uint32_t material) {
    // Standard K1 and K2 surfacemat.2da IDs as listed in PyKotor's
    // SurfaceMaterial. Unknown and custom materials default to blocked.
    return material==1 || (material>=3 && material<=6) ||
           (material>=9 && material<=14) || material==18 || material==30;
}

std::vector<WalkTriangle> decodeWalkmesh(const std::vector<std::uint8_t>& wok,bool foliage=false) {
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
    // Exterior or effects-only rooms can intentionally lack any floor.
    if(!nv && !nf && wok.size()==header)return {};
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
    for(std::size_t i=0;i<nv;++i) {
        const auto off=verts+12*i;
        const Vec3 v{number(off),number(off+4),number(off+8)};
        if(!valid(v))throw std::runtime_error("Invalid WOK vertex");
        points[i]=v;
    }
    std::vector<WalkTriangle> result;
    result.reserve(nf);
    for(std::size_t i=0;i<nf;++i) {
        const auto off=faces+12*i;
        const auto a=word(off),b=word(off+4),c=word(off+8);
        if(a>=nv || b>=nv || c>=nv)throw std::runtime_error("Invalid WOK face index");
        const auto material=word(materials+4*i);
        if(foliage ? material!=3 && material!=19 : !walkable(material))continue;
        const WalkTriangle face{points[a],points[b],points[c],static_cast<int>(material)};
        if(foliage || floorSlope(face))result.push_back(face);
    }
    return result;
}

struct Edge {Vec3 a,b;};
struct Face {
    WalkTriangle t;
    std::size_t firstWall{}, endWall{};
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

struct WalkMesh::Mesh {
    std::vector<Face> faces;
    std::vector<Edge> walls;
    std::vector<Node> nodes;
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

    // An overlapping face can also cover a seam. The stepped corridor in
    // the Tomb of Tulak Hord has duplicate slivers inside a larger face.
    // Check both ends at the same height and require the midpoint strictly
    // inside, so a parallel ledge or a separate floor is still a barrier.
    static bool embedded(Vec3 a,Vec3 b,const WalkTriangle& t) {
        auto inside=[&](Vec3 p,Vec3 q){
            const auto side=delta(q,p);
            const double tol=seam*std::sqrt(dot(side,side));
            const double u=cross(side,delta(a,p)),v=cross(side,delta(b,p));
            return u>=-tol&&v>=-tol&&u+v>2*tol;
        };
        if(!inside(t.a,t.b)||!inside(t.b,t.c)||!inside(t.c,t.a))return false;
        const auto ab=delta(t.b,t.a),ac=delta(t.c,t.a);
        auto level=[&](Vec3 p){
            const auto v=delta(p,t.a);
            const double rise=(cross(v,ac)*ab.z+cross(ab,v)*ac.z)/cross(ab,ac);
            return std::abs(v.z-rise)<.01;
        };
        return level(a)&&level(b);
    }

    // Remove portions shared by an oppositely directed walkable edge.
    // Matching intervals also handles steps and one long edge meeting
    // several shorter neighbours, without creating invisible barriers.
    void addBoundary(Vec3 a,Vec3 b,std::size_t& budget) {
        const auto ab=delta(b,a);
        const double length2=dot(ab,ab),tol=std::sqrt(length2)*seam;
        std::vector<std::pair<double,double>> shared;
        auto adjacent=[&](Vec3 u,Vec3 v) {
            const auto au=delta(u,a),av=delta(v,a);
            if(std::abs(cross(ab,au))>tol || std::abs(cross(ab,av))>tol)return;
            const double from=dot(ab,av)/length2,to=dot(ab,au)/length2;
            const double lo=std::max(0.0,from),hi=std::min(1.0,to);
            if(hi<=lo)return;
            for(double t:{lo,hi})
                if(std::abs(mix(a,b,t).z-mix(v,u,(t-from)/(to-from)).z)>stepHeight)return;
            shared.emplace_back(lo,hi);
        };
        auto box=around(a,0.001f);box.include(b);
        box.x0-=0.001f;box.y0-=0.001f;box.x1+=0.001f;box.y1+=0.001f;
        bool covered=false;
        query(box,[&](const Face& f) {
            if(!budget--)throw std::runtime_error("Walkmesh has too many overlapping faces");
            const auto& t=f.t;
            if(covered)return;
            if(embedded(a,b,t)){covered=true;return;}
            adjacent(t.a,t.b);adjacent(t.b,t.c);adjacent(t.c,t.a);
        });
        if(covered)return;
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

    bool ground(Vec3& p,float best=stepHeight+0.001f,int* material=nullptr) const {
        float height=p.z;
        bool found=false;
        query(around(p,0.0001f),[&](const Face& f) {
            const auto& t=f.t;
            const auto v=delta(p,t.a),ab=delta(t.b,t.a),ac=delta(t.c,t.a);
            const auto det=cross(ab,ac),u=cross(v,ac)/det,w=cross(ab,v)/det;
            if(u< -1e-6 || w< -1e-6 || u+w>1.000001)return;
            const float z=float(t.a.z+ab.z*u+ac.z*w);
            const float dz=std::abs(z-p.z);
            if(dz<=best){
                best=dz;height=z;found=true;
                if(material)*material=t.material;
            }
        });
        p.z=height;
        return found;
    }

    // Project the player's horizontal disc out of its deepest contact.
    // Retain the tangential component so diagonal movement slides along walls.
    bool contact(Vec3& p) const {
        const auto extent=radius;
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
                if(dist2>1.e-15)correction={diff.x*factor,diff.y*factor,0};
                else {
                    // A requested starting point exactly on a boundary has
                    // no radial direction. Winding gives the inward normal.
                    const float s=float((extent+0.0001)/std::sqrt(l2));
                    correction={-ab.y*s,ab.x*s,0};
                }
            }
        });
        p.x+=correction.x;p.y+=correction.y;
        return blocked;
    }
    void step(Vec3& feet,float dx,float dy) const {
        auto p=feet;
        p.x+=dx;p.y+=dy;
        for(int i=0;i<6;++i) {
            p.z=feet.z;
            if(!ground(p))return;
            if(!contact(p)){feet=p;return;}
        }
    }

    explicit Mesh(const std::vector<WalkTriangle>& walk) {
        if(walk.size()>maxFaces)throw std::runtime_error("Too many floor triangles");
        for(auto t:walk) {
            if(!valid(t.a)||!valid(t.b)||!valid(t.c))throw std::runtime_error("Invalid floor vertex");
            if(!floorSlope(t))continue;
            if(area(t)<0)std::swap(t.b,t.c);
            faces.push_back({t,0,0});
        }
        if(faces.empty())throw std::runtime_error("Room has no usable floor");
        partition(0,faces.size());
        std::size_t budget=32000000;
        for(auto& f:faces) {
            f.firstWall=walls.size();
            const auto& t=f.t;
            addBoundary(t.a,t.b,budget);
            addBoundary(t.b,t.c,budget);
            addBoundary(t.c,t.a,budget);
            f.endWall=walls.size();
        }
    }
};

std::size_t WalkMesh::count() const noexcept {
    return mesh_ ? mesh_->faces.size() : 0;
}

void Grass::scatter(const Resources& db,const std::vector<std::string>& rooms,
                    float density,std::array<float,4> probabilities) {
    patches.clear();
    if(density<=0 || rooms.size()>512)return;
    // The probabilities belong to the four quadrants in the ARE grass
    // atlas. Keep a repeatable layout across map changes and save reloads.
    float sum=0;
    for(auto& p:probabilities){sum+=std::clamp(p,0.f,1.f);p=sum;}
    if(sum<=0)return;
    std::uint32_t seed=0xb9e37791u;
    auto random=[&](){
        seed=seed*1664525u+1013904223u;
        return float(seed>>8)/16777216.f;
    };
    std::unordered_map<std::uint64_t,std::size_t> patchesByCell;
    std::size_t remaining=524288;
    for(const auto& name:rooms) {
        if(name.empty() || !db.has(name,2016))continue;
        for(const auto& face:decodeWalkmesh(db.read(name,2016),true)) {
            const auto amount=.5*std::abs(area(face))*density;
            const auto count=static_cast<std::size_t>(std::min(amount+random(),double(remaining)));
            const auto ab=delta(face.b,face.a),ac=delta(face.c,face.a);
            for(std::size_t i=0;i<count;++i) {
                auto u=random(),v=random();
                if(u+v>1){u=1-u;v=1-v;}
                const Position point{face.a.x+ab.x*u+ac.x*v,face.a.y+ab.y*u+ac.y*v,face.a.z+ab.z*u+ac.z*v};
                const auto x=static_cast<int>(std::floor(point.x/8.f));
                const auto y=static_cast<int>(std::floor(point.y/8.f));
                const auto key=std::uint64_t(std::uint32_t(x))<<32 | std::uint32_t(y);
                auto cell=patchesByCell.try_emplace(key,patches.size());
                if(cell.second) {
                    if(patches.size()>=8192)return;
                    patches.push_back({float(x*8+4),float(y*8+4)});
                }
                const float choice=random()*sum;
                unsigned quadrant=0;
                while(quadrant<3 && choice>=probabilities[quadrant])++quadrant;
                patches[cell.first->second].sites.push_back({point,quadrant});
            }
            remaining-=count;
            if(!remaining)return;
        }
    }
}

bool WalkMesh::snap(Position& feet) const {
    if(!mesh_ || !valid(feet))return false;
    auto p=feet;
    if(!mesh_->ground(p,200001.f))return false;
    for(int i=0;i<8;++i) {
        if(!mesh_->contact(p)){feet=p;return true;}
        if(!mesh_->ground(p))return false;
    }
    return false;
}

int WalkMesh::surface(Position feet) const {
    int result=-1;
    if(mesh_ && valid(feet))mesh_->ground(feet,stepHeight+0.001f,&result);
    return result;
}

bool WalkMesh::move(Position& feet,float dx,float dy) const {
    if(!mesh_ || !valid(feet) || !std::isfinite(dx) || !std::isfinite(dy))return false;
    const double distance=std::hypot(double(dx),double(dy));
    // Discard unusually large deltas (suspend/resume). Sweep in increments
    // well below the collision radius so a single frame cannot skip a gap.
    if(distance<=0 || distance>32)return false;
    auto p=feet;
    if(!mesh_->ground(p) || mesh_->contact(p))return false;
    const int steps=static_cast<int>(std::ceil(distance/0.04));
    const float x=dx/float(steps),y=dy/float(steps);
    for(int i=0;i<steps;++i)mesh_->step(p,x,y);
    if(p.x==feet.x && p.y==feet.y)return false;
    feet=p;
    return true;
}

WalkMesh load_walk(const Resources& db,std::string layout) {
    const auto bytes=db.read(std::move(layout),3000);
    if(bytes.size()>1024*1024)throw std::runtime_error("Oversized PC walk layout");
    std::istringstream input(std::string(bytes.begin(),bytes.end()));
    input.imbue(std::locale::classic());
    std::string token;
    while(input>>token && token!="roomcount") {}
    unsigned count=0;
    if(!(input>>count) || !count || count>512)throw std::runtime_error("Invalid walk room count");
    std::vector<WalkTriangle> floor;
    std::set<std::string> seen;
    bool cutscene=false;
    for(unsigned i=0;i<count;++i) {
        std::string name;
        Position origin;
        if(!(input>>name>>origin.x>>origin.y>>origin.z) || !valid(origin))
            throw std::runtime_error("Invalid walk layout record");
        for(char& c:name)if(c>='A' && c<='Z')c=char(c-'A'+'a');
        if(name=="****")continue;
        // Authored cutscene stages often contain only a render model.
        // Never permit player movement through a missing gameplay floor.
        if(name.rfind("stuntroom",0)==0 && !db.has(name,2016) && db.has(name,2002)) {
            cutscene=true;
            continue;
        }
        if(!seen.insert(name).second)throw std::runtime_error("Duplicate walk room");
        try {
            auto part=decodeWalkmesh(db.read(name,2016));
            if(part.size()>maxFaces-floor.size())throw std::runtime_error("Too many area faces");
            floor.insert(floor.end(),part.begin(),part.end());
        } catch(const std::runtime_error& e) {
            throw std::runtime_error(name+": "+e.what());
        }
    }
    WalkMesh result;
    if(floor.empty()&&cutscene)return result;
    result.mesh_=std::make_shared<WalkMesh::Mesh>(floor);
    return result;
}
} // namespace k1
