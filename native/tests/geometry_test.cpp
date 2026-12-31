// SPDX-License-Identifier: GPL-3.0-or-later
#include "../core/geometry.hpp"
#include "../core/resources.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace {
using Bytes = std::vector<std::uint8_t>;
namespace fs = std::filesystem;
void check(bool pass) {
    if (!pass) throw std::runtime_error("Invalid native PC mesh test result");
}
struct Data {
    fs::path root = fs::temp_directory_path() /
        ("k1-layout-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Data() {
        check(fs::create_directory(root));
        fs::create_directory(root/"Override");
    }
    ~Data() { std::error_code ec; fs::remove_all(root,ec); }
    void save(const char* name, const Bytes& bytes) const {
        std::ofstream out(root/name,std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()),static_cast<std::streamsize>(bytes.size()));
        out.close();
        check(static_cast<bool>(out));
    }
    void layout(const std::string& text) const {
        save("Override/scene.lyt", Bytes(text.begin(),text.end()));
    }
};
void u32(Bytes& b,std::size_t i,std::uint32_t value) {
    for (unsigned j=0; j<4; ++j) b.at(i+j)=static_cast<std::uint8_t>(value>>(j*8));
}
void f32(Bytes& b,std::size_t i,float value) {
    std::uint32_t bits=0;
    std::memcpy(&bits,&value,4);
    u32(b,i,bits);
}

void stub_index(const Data& files) {
    // The two test meshes and layout come from Override. The intentionally
    // absent archive checks that the loader does not touch unrelated BIFs.
    Bytes key(112);
    std::memcpy(key.data(),"KEY V1  ",8);
    u32(key,8,1); u32(key,12,1); u32(key,16,64); u32(key,20,90);
    u32(key,68,76); u32(key,72,14);
    std::memcpy(key.data()+76,"data/test.bif",14);
    key.at(90)='x';
    u32(key,106,2002);
    files.save("chitin.key",key);
}
constexpr std::size_t rootNode=12+196, meshNode=12+280, header=meshNode+80;
Bytes model() {
    Bytes b(12+736);
    u32(b,4,736); u32(b,8,36);
    u32(b,12,4273776); u32(b,12+40,196);
    // A root rotating ninety degrees about Z. Child and vertices in the
    // local frame must rotate with it before the layout offset is added.
    f32(b,rootNode+16,1); f32(b,rootNode+28,1); f32(b,rootNode+40,1);
    u32(b,rootNode+44,276); u32(b,rootNode+48,1); u32(b,12+276,280);
    b[meshNode]=0x21;
    f32(b,meshNode+16,2); f32(b,meshNode+28,1);
    u32(b,header+8,704); u32(b,header+12,1);
    u32(b,header+252,12); b[header+304]=3; b[header+313]=1;
    b[12+704+28]=1; b[12+704+30]=2;
    return b;
}
void reject(const k1::Resources& db) {
    try { (void)k1::load_geometry(db,"scene"); }
    catch (const std::runtime_error&) { return; }
    throw std::runtime_error("Invalid scene accepted");
}

void textures() {
    // Synthetic PC TPC with three BC1 mip levels. Preserve even the 2x2
    // and 1x1 mips, which still occupy one complete compressed block each.
    Bytes tpc(128+24);
    u32(tpc,0,8); f32(tpc,4,1.f); tpc[8]=tpc[10]=4; tpc[12]=2; tpc[13]=3;
    tpc[128]=255; tpc[151]=63;
    const std::string meta="envmaptexture Sample\r\nclamp 3\r\n";
    tpc.insert(tpc.end(),meta.begin(),meta.end());
    const auto mip=k1::read_tpc(tpc);
    check(mip.environment=="sample" && mip.clamp && mip.format==k1::PixelFormat::BC1 &&
          mip.pixels.size()==24 && mip.pixels.back()==63);
    for(const auto length:{0u,127u,128u,135u,151u}) {
        bool failed=false;
        try { (void)k1::read_tpc(Bytes(tpc.begin(),tpc.begin()+length)); }
        catch(const std::runtime_error&) { failed=true; }
        check(failed);
    }
    auto cube=tpc;
    cube.resize(128); cube[10]=24; cube[12]=4;
    u32(cube,0,16); cube.resize(128+6*3*16);
    const auto six=k1::read_tpc(cube);
    check(six.cube && six.slices==6 && six.height==4 && six.levels==3 && six.format==k1::PixelFormat::BC3);
    auto cycle=tpc;
    cycle.resize(128+96); cycle[8]=cycle[10]=8; cycle[13]=1; u32(cycle,0,96);
    const std::string timing="proceduretype cycle\r\nnumx 2\r\nnumy 2\r\nfps 15\r\nblending additive";
    cycle.insert(cycle.end(),timing.begin(),timing.end());
    auto animated=k1::read_tpc(cycle);
    check(animated.slices==4 && animated.width==4 && animated.levels==3 &&
          animated.fps==15 && animated.blend==k1::Blend::Add);

    // Two pixels stored top first. Both uncompressed and RLE must land
    // in the MDX bottom-left convention. Pixel values start as BGR.
    Bytes tga(18);
    tga[2]=2; tga[12]=1; tga[14]=2; tga[16]=24; tga[17]=32;
    tga.insert(tga.end(),{1,2,3,4,5,6});
    check(k1::read_tga(tga).pixels==Bytes({6,5,4,255,3,2,1,255}));
    tga[2]=10;
    tga.resize(18); tga.insert(tga.end(),{0x81,1,2,3});
    check(k1::read_tga(tga).pixels==Bytes({3,2,1,255,3,2,1,255}));
    tga[18]=0x82;
    bool invalid=false;
    try { (void)k1::read_tga(tga); } catch(const std::runtime_error&) { invalid=true; }
    check(invalid);

    Data files;
    stub_index(files);
    files.layout("roomcount 2\n**** 5 4 3\nleft 0 0 0");
    auto mdl=model();
    Bytes mdx(120);
    u32(mdl,8,120);
    u32(mdl,header+252,40); u32(mdl,header+256,39);
    u32(mdl,header+264,12); u32(mdl,header+272,24); u32(mdl,header+276,32);
    mdl[header+308]=1;
    std::memcpy(mdl.data()+header+88,"Test",4);
    std::memcpy(mdl.data()+header+120,"Light",5);
    f32(mdx,40,1); f32(mdx,84,1);
    f32(mdx,12,1); f32(mdx,24,-.5f); f32(mdx,28,2); f32(mdx,32,.25f); f32(mdx,36,.75f);
    files.save("Override/left.mdl",mdl);
    files.save("Override/left.mdx",mdx);
    tga[18]=0x81;
    files.save("Override/light.tga",tga);
    // File ID and key order are not required to match in an ERF.
    Bytes erf(224);
    std::memcpy(erf.data(),"ERF V1.0",8);
    u32(erf,16,2); u32(erf,24,160); u32(erf,28,208);
    std::memcpy(erf.data()+160,"TEST",4); u32(erf,176,1); u32(erf,180,3007);
    std::memcpy(erf.data()+184,"other",5); u32(erf,204,3007);
    u32(erf,208,224); u32(erf,212,static_cast<unsigned>(cube.size()));
    u32(erf,216,static_cast<unsigned>(224+cube.size())); u32(erf,220,static_cast<unsigned>(tpc.size()));
    erf.insert(erf.end(),cube.begin(),cube.end());
    erf.insert(erf.end(),tpc.begin(),tpc.end());
    files.save("swpc_tex_tpa.erf",erf);
    k1::Resources db(files.root);
    auto scene=k1::load_geometry(db,"scene");
    check(scene.rooms==1 && scene.sections.size()==1 && scene.textures.size()==2);
    check(scene.sections.at(0).base=="test" && scene.sections[0].lightmap=="light");
    check(scene.textures.at("test").pixels==mip.pixels);
    const auto& a=scene.surfaces.at(0);
    check(a.normal.y==1 && a.u==-.5f && a.v==2 && a.lightU==.25f && a.lightV==.75f);
    k1::append_model(scene,db,{"left","","",""},{{2,3,4}});
    check(scene.instances.size()==1 && scene.vertices.size()==6 && scene.sections.back().object==0);
    invalid=false;
    try { k1::append_model(scene,db,{"left","","absent",""},{}); }
    catch(const std::runtime_error&) { invalid=true; }
    check(invalid && scene.vertices.size()==6 && scene.surfaces.size()==6 && scene.indices.size()==6);
    u32(mdl,header+276,36); files.save("Override/left.mdl",mdl);
    reject(db);
    u32(erf,216,160); files.save("swpc_tex_tpa.erf",erf);
    invalid=false;
    try { k1::TextureSource broken(db); } catch(const std::runtime_error&) { invalid=true; }
    check(invalid);
}
} // namespace

void test_geometry() {
    textures();
    Data files;
    stub_index(files);
    files.layout("beginlayout\r\n roomcount 2\r\n left 10 5 -3\r\n right -10 4 1\r\n donelayout");
    auto mdl=model();
    Bytes mdx(36);
    f32(mdx,12,1); f32(mdx,28,1);
    files.save("Override/left.mdl",mdl);
    files.save("Override/left.mdx",mdx);
    // Right room uses a second level of indirection for packed indices.
    u32(mdl,header+188,692); u32(mdl,header+192,1); u32(mdl,12+692,730);
    files.save("Override/right.mdl",mdl);
    files.save("Override/right.mdx",mdx);
    const k1::Resources db(files.root);
    const auto scene=k1::load_geometry(db,"scene");
    check(scene.rooms==2 && scene.vertices.size()==6 &&
          scene.indices==std::vector<std::uint32_t>{0,1,2,3,4,5});
    const auto& v=scene.vertices;
    check(v[0].x==11 && v[0].y==7 && v[0].z==-3);
    check(v[1].x==11 && v[1].y==8 && v[2].x==10 && v[2].y==7);
    check(v[3].x==-9 && v[3].y==6 && v[3].z==1);

    for (auto pos : {rootNode+44,header+188,header+260,header+324}) {
        auto invalid=mdl;
        u32(invalid,pos,0xffffffffu);
        files.save("Override/right.mdl",invalid);
        reject(db);
    }
    for (int mode=0; mode<3; ++mode) {
        auto invalid=mdl;
        if (mode==0) u32(invalid,12+276,196); // cyclic tree
        if (mode==1) invalid[12+730]=3; // vertex outside mesh
        if (mode==2) u32(invalid,meshNode+16,0x7fc00000u); // NaN
        files.save("Override/right.mdl",invalid);
        reject(db);
    }
    files.save("Override/right.mdl",mdl);
    files.save("Override/right.mdx",Bytes(35));
    reject(db);
    files.layout("roomcount 50100");
    reject(db);
    files.layout("roomcount 1\n../left 0 0 0");
    reject(db);
}

// Optional private-data test, usable with either the dedicated import pack
// after extraction or a full English GOG 1.03 PC directory.
void test_geometry_pc(const std::filesystem::path& root) {
    const k1::Resources db(root);
    const auto scene=k1::load_geometry(db);
    check(scene.rooms==15 && scene.vertices.size()==169781 && scene.indices.size()==78319*3);
    for (auto index:scene.indices) check(index < scene.vertices.size());
    for (auto p:scene.vertices)
        check(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z));
    check(scene.surfaces.size()==scene.vertices.size() && scene.sections.size()==502);
    if(fs::exists(root/"TexturePacks"/"swpc_tex_tpa.erf") && fs::exists(root/"data"/"lightmaps.bif")) {
        std::size_t baked=0;
        for(const auto& section:scene.sections) {
            check(scene.textures.count(section.base)>0);
            if(scene.textures.count(section.lightmap)) baked+=section.count;
        }
        check(baked==61916*3 && scene.textures.size()==125 && scene.textures.at("cm_endar").cube);
        k1::Geometry actor;
        k1::append_model(actor,db,{"pmbam","","pmhc01",""},{});
        check(actor.vertices.size()==1920 && actor.indices.size()==2703*3 && actor.instances.size()==1);
        float high=0;
        for(auto point:actor.vertices) high=std::max(point.z,high);
        check(high>1.7f && high<1.9f);
    }
}
