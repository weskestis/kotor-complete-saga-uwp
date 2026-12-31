// SPDX-License-Identifier: GPL-3.0-or-later
#include "../core/geometry.hpp"
#include "../core/resources.hpp"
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
} // namespace

void test_geometry() {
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
}
