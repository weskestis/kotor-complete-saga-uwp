// SPDX-License-Identifier: GPL-3.0-or-later
// Small synthetic BWM floors. No game files required.
#include "../core/walk.hpp"
#include "../core/resources.hpp"
#include "../core/module.hpp"
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>

namespace {
using Bytes=std::vector<std::uint8_t>;
using Point=k1::Position;
namespace fs=std::filesystem;
void require(bool ok) {
    if(!ok) throw std::runtime_error("Walkmesh check failed");
}
bool near(float a,float b) { return std::abs(a-b)<.002f; }
void put(Bytes& b,std::size_t pos,std::uint32_t n) {
    for(unsigned i=0;i<4;++i)b.at(pos+i)=static_cast<std::uint8_t>(n>>(8*i));
}
void putf(Bytes& b,std::size_t pos,float v) {
    std::uint32_t n;
    std::memcpy(&n,&v,4);
    put(b,pos,n);
}
struct Files {
    fs::path root=fs::temp_directory_path()/
        ("k1-wok-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    void save(const char* file,const Bytes& bytes) {
        std::ofstream out(root/file,std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()),static_cast<std::streamsize>(bytes.size()));
        out.close();
        require(bool(out));
    }
    Files() {
        require(fs::create_directory(root));
        fs::create_directory(root/"Override");
        Bytes key(112);
        std::memcpy(key.data(),"KEY V1  ",8);
        put(key,8,1);put(key,12,1);put(key,16,64);put(key,20,90);
        put(key,68,76);put(key,72,14);
        std::memcpy(key.data()+76,"data/test.bif",14);
        key[90]='x';
        put(key,106,2016);
        save("chitin.key",key);
        const std::string lyt="roomcount 2\nA 51 77 -6\nB 0 0 0\n";
        save("Override/grid.lyt",Bytes(lyt.begin(),lyt.end()));
        Bytes blank(136);
        std::memcpy(blank.data(),"BWM V1.0",8);
        put(blank,8,1);
        save("Override/b.wok",blank);
    }
    ~Files() { std::error_code ec;fs::remove_all(root,ec); }
    k1::WalkMesh read(const Bytes& wok) {
        save("Override/a.wok",wok);
        return k1::load_walk(k1::Resources(root),"grid");
    }
    void reject(const Bytes& data) {
        try { (void)read(data); }
        catch(const std::runtime_error&) { return; }
        throw std::runtime_error("Bad WOK accepted");
    }
};
struct Tile { float x0,x1,y0,y1,z0=0,z1=0; unsigned material=10; };
Bytes floor_tiles(std::initializer_list<Tile> tiles) {
    const auto count=static_cast<unsigned>(tiles.size());
    unsigned v=136,f=v+48*count,m=f+24*count;
    Bytes wok(m+8*count);
    std::memcpy(wok.data(),"BWM V1.0",8);
    put(wok,8,1);putf(wok,60,17);
    put(wok,72,4*count);put(wok,76,v);
    put(wok,80,2*count);put(wok,84,f);put(wok,88,m);
    unsigned start=0;
    for(auto t:tiles) {
        for(float p:{t.x0,t.y0,t.z0, t.x1,t.y0,t.z0, t.x1,t.y1,t.z1, t.x0,t.y1,t.z1}) {
            putf(wok,v,p);
            v+=4;
        }
        // The second triangle winds the other way.
        for(unsigned i:{0u,1u,2u,0u,3u,2u}) {
            put(wok,f,start+i);
            f+=4;
        }
        put(wok,m,t.material);put(wok,m+4,t.material);
        m+=8;start+=4;
    }
    return wok;
}
} // namespace

void test_walk() {
    Files files;
    const auto flat=floor_tiles({{-4,2,-2,4}});
    auto mesh=files.read(flat);
    require(mesh.count()==2);
    Point p{0,0,3};
    require(mesh.snap(p) && p.z==0);
    require(!mesh.move(p,0,0));
    require(!mesh.move(p,std::numeric_limits<float>::quiet_NaN(),1));
    require(!mesh.move(p,0,100) && p.x==0 && p.y==0);
    require(mesh.move(p,3,2) && near(p.x,1.77f) && near(p.y,2));
    p={2,2,0};
    require(mesh.snap(p) && near(p.x,1.77f));
    p={20,20,0};
    require(!mesh.snap(p) && !mesh.move(p,1,0) && p.x==20);

    // A 2 cm void cannot be skipped by one long move. Non-walkable tiles
    // also remain blocked, even though the material quad itself is level.
    mesh=files.read(floor_tiles({{-4,2,-2,4},{-4,2,4.02f,12}}));
    p={0,0,0};
    require(mesh.move(p,0,10) && near(p.y,3.77f));
    mesh=files.read(floor_tiles({{-4,2,-2,4},{-4,2,4,7,0,0,7},{-4,2,7,13}}));
    p={0,0,0};
    require(mesh.count()==4 && mesh.move(p,0,10) && near(p.y,3.77f));

    // One full-width seam meets two half-width ramps. Cross a short step
    // after the ramp, but never cross the larger drop beyond it.
    mesh=files.read(floor_tiles({{-4,2,-1,2},{-4,0,2,5,0,1.5f},{0,2,2,5,0,1.5f},
                                 {-4,2,5,7,1.7f,1.7f},{-4,2,7,10}}));
    p={0,0,0};
    require(mesh.move(p,0,3) && near(p.z,.5f));
    require(mesh.move(p,0,6) && near(p.y,6.77f) && near(p.z,1.7f));
    require(mesh.move(p,0,-6) && near(p.z,0));
    // A short, steep bevel is valid, but a tall vertical rise is blocked.
    mesh=files.read(floor_tiles({{-2,2,0,2},{-2,2,2,2.05f,0,.2f},
                                 {-2,2,2.05f,6,.2f,.2f},{-2,2,6,6.1f,.2f,2}}));
    p={0,1,0};
    require(mesh.move(p,0,6) && near(p.y,5.77f) && near(p.z,.2f));
    mesh=files.read(floor_tiles({{-5,5,-4,6},{-2,2,-1,3,4,4}}));
    p={0,0,4.1f};
    require(mesh.snap(p) && near(p.z,4) && mesh.move(p,0,5) && near(p.y,2.77f));
    p={0,0,.1f};
    require(mesh.snap(p) && near(p.z,0) && mesh.move(p,0,5) && near(p.y,5));

    for(unsigned pos:{0u,8u,72u,76u,80u,84u,88u,136u,184u}) {
        auto bad=flat;put(bad,pos,0xffffffffu);files.reject(bad);
    }
    auto overlap=flat;put(overlap,88,184);files.reject(overlap);
    files.reject(Bytes(flat.begin(),flat.end()-1));
}

void test_walk_pc(const std::filesystem::path& root) {
    const k1::Resources db(root);
    const auto mesh=k1::load_walk(db);
    const auto entry=k1::load_module(root,"end_m01aa",&db).entry;
    Point p{entry.x,entry.y,entry.z};
    require(mesh.count()==540 && mesh.snap(p) && near(p.z,entry.z));
    // Aim at the first doorway and traverse two inter-room seams.
    require(mesh.move(p,0,20.713f-p.y) && mesh.move(p,12,0) && mesh.move(p,20,0));
    require(p.x>47 && near(p.z,entry.z));
    require(mesh.move(p,5,0) && p.x>48 && p.x<49);
}
