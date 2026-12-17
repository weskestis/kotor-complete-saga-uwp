// SPDX-License-Identifier: GPL-3.0-or-later
#include "RoomLoader.hpp"
#include "RoomWalk.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <sstream>
#include <utility>
#include <stdexcept>
#include <string>

namespace {
namespace fs=std::filesystem;
void put(std::string& data,unsigned pos,unsigned x) {
    for(unsigned i=0;i<4;++i)data.at(pos+i)=static_cast<char>(x>>(8*i));
}
void number(std::string& data,unsigned pos,float x) {
    unsigned bits;
    std::memcpy(&bits,&x,4);
    put(data,pos,bits);
}
void save(const fs::path& path,const std::string& data) {
    std::ofstream f(path,std::ios::binary);
    f.write(data.data(),static_cast<std::streamsize>(data.size()));
    assert(f.good());
}

// Synthetic PC binary model and world-space WOK. No retail game files.
struct SyntheticRoom {std::string mdl,mdx,wok;};
SyntheticRoom buildRoom(bool k2) {
    constexpr unsigned base=12,node=base+196,m=node+80,face=m+340;
    std::string mdl(face+32,0),mdx(60,0),wok(188,0);
    put(mdl,4,static_cast<unsigned>(mdl.size())-base); put(mdl,8,60);
    put(mdl,base,k2?4285200:4273776); put(mdl,base+40,196);put(mdl,base+44,1);
    put(mdl,node,33);number(mdl,node+28,1);
    put(mdl,m+8,face-base);put(mdl,m+12,1);
    mdl.replace(m+88,4,"DECK");put(mdl,m+252,20); put(mdl,m+256,3);
    put(mdl,m+272,12); put(mdl,m+304,3);mdl[m+313]=1;
    mdl[face+28]=1;mdl[face+30]=2;
    wok.replace(0,8,"BWM V1.0"); put(wok,8,1); put(wok,72,3);
    put(wok,76,136);put(wok,80,1);put(wok,84,172);put(wok,88,184);
    put(wok,176,1);put(wok,180,2);put(wok,184,10);
    for(unsigned i=0;i<3;++i) {
        const float x=i==1?8.f:0.f,y=i==2?8.f:0.f;
        number(mdx,20*i,x);number(mdx,20*i+4,y);
        number(wok,136+12*i,x+100);number(wok,140+12*i,y-5);number(wok,144+12*i,3);
    }
    return {std::move(mdl),std::move(mdx),std::move(wok)};
}

void makeRoom(const fs::path& dir,const std::string& name,bool k2=false) {
    auto bytes=buildRoom(k2);
    save(dir/(name+".mDL"),bytes.mdl);
    save(dir/(name+".mdx"),bytes.mdx);
    save(dir/(name+".WOK"),bytes.wok);
}

// One archive contains a complete model, WOK and LYT. This tests the real
// handoff from archive discovery to the model, texture and collision readers.
void makeArchive(const fs::path& source,const fs::path& out) {
    std::string key(96+4*22,0),bif(20+4*16,0);
    key.replace(0,8,"KEY V1  ");put(key,8,1);put(key,12,4);put(key,16,64);put(key,20,96);
    put(key,68,76);put(key,72,16);key.replace(76,15,"data/models.bif");
    bif.replace(0,8,"BIFFV1  ");put(bif,8,4);put(bif,16,20);
    auto add=[&](unsigned i,unsigned kind,const std::string& data) {
        const unsigned k=96+22*i,b=20+16*i;
        key.replace(k,6,"packed");put(key,k+16,kind);put(key,k+18,i);
        put(bif,b,i);put(bif,b+4,static_cast<unsigned>(bif.size()));
        put(bif,b+8,static_cast<unsigned>(data.size()));put(bif,b+12,kind);
        bif+=data;
    };
    auto read=[&](const std::string& ext) {
        std::ifstream file(source/("North."+ext),std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(file),{});
    };
    add(0,2002,read("mDL"));add(1,3008,read("mdx"));add(2,2016,read("WOK"));
    add(3,3000,"beginlayout\nroomcount 1\npacked 100 -5 3\ndonelayout\n");
    save(out/"chitin.key",key);save(out/"models.bif",bif);
}

// All entries below are virtual. This also exercises a disconnect between
// selecting a folder and opening a required file, without touching the disk.
void testBrokeredRoom() {
    auto room=buildRoom(true);
    auto file=[](const fs::path& path,const std::string& data) {
        return saga::GameFile{path,[data]{
            return std::make_unique<std::istringstream>(data,std::ios::in|std::ios::binary);
        }};
    };
    auto offline=[]()->std::unique_ptr<std::istream> {
        throw std::runtime_error("USB disconnected");
    };
    saga::GameFiles catalog;
    auto& list=catalog.files;
    list.push_back(file("Rooms/Remote.mdl",room.mdl));
    list.push_back(file("rOOMS/ReMoTe.MDX",room.mdx));
    list.push_back(file("Rooms/REMOTE.wok",room.wok));
    list.push_back(file("area.LYT","beginlayout\nroomcount 1\nremote 101 -5 3\ndonelayout\n"));
    auto loaded=saga::loadRoom(catalog,2,0);
    assert(loaded.room.name=="remote" && loaded.room.textures.empty() && !loaded.warning.empty());
    assert(loaded.room.parts.front().vertices.front().position.x==101);
    assert(loaded.room.walk.front().a.x==100);
    std::string tga(21,0),pack(192,0);
    tga[2]=2;tga[12]=tga[14]=1;tga[16]=24;tga[20]=27;
    pack.replace(0,8,"ERF V1.0");put(pack,16,1);put(pack,24,160);put(pack,28,184);
    pack.replace(160,4,"Deck");put(pack,180,3);put(pack,184,192);put(pack,188,21);
    list.push_back(file("TexturePacks/test.erf",pack+tga));
    tga[20]=71;
    list.push_back(file("Override/dEcK.tga",tga));
    loaded=saga::loadRoom(catalog,2,0);
    assert(loaded.warning.empty() && loaded.room.textures.at("deck").rgba.front()==71);
    list.back().open=offline;
    loaded=saga::loadRoom(catalog,2,0);
    assert(loaded.warning.empty() && loaded.room.textures.at("deck").rgba.front()==27);
    list[4].open=offline;
    loaded=saga::loadRoom(catalog,2,0);
    assert(loaded.room.textures.empty() && loaded.warning.find("Missing textures")!=std::string::npos);
    list[1].open=offline;
    try { saga::loadRoom(catalog,2,0);assert(false); }
    catch(const std::runtime_error& e) {assert(std::string(e.what()).find("USB disconnected")!=std::string::npos);}
    list.erase(list.begin()+1);
    try { saga::loadRoom(catalog,2,0);assert(false); }
    catch(const std::runtime_error& e) {assert(*e.what());}
}

void expectFailure(const fs::path& root,unsigned game) {
    try { saga::loadRoom(root,game,0); assert(false); }
    catch(const std::runtime_error& e) {assert(*e.what());}
}
}

int main() {
    testBrokeredRoom();
    const auto root=fs::temp_directory_path()/("saga-rooms-"+std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    const auto game=root/"KOTOR1",other=root/"KOTOR2",dir=game/"RoOms";
    assert(fs::create_directories(dir) && fs::create_directory(other));
    expectFailure(root,0); expectFailure(root,1);
    makeRoom(dir,"North");
    auto result=saga::loadRoom(root,1,0);
    assert(result.index==0 && result.count==1 && result.room.name=="north");
    assert(result.room.parts.size()==1 && result.room.walk.size()==1);
    assert(result.room.parts.front().vertices.front().position.x==100);
    assert(result.room.textures.empty() && !result.warning.empty());
    expectFailure(root,2);
    save(game/"area.LyT","beginlayout\n roomcount 1\n  NORTH 101 -5 3\n donelayout\n");
    std::string tga(21,0),erf(192,0);
    tga[2]=2;tga[12]=tga[14]=1;tga[16]=24;tga[20]=42;
    erf.replace(0,8,"ERF V1.0");put(erf,16,1);put(erf,24,160);put(erf,28,184);
    erf.replace(160,4,"Deck");put(erf,180,3);put(erf,184,192);put(erf,188,21);
    assert(fs::create_directory(game/"TexturePacks"));
    save(game/"TexturePacks"/"demo.ERF",erf+tga);
    result=saga::loadRoom(root,1,-1);
    assert(result.warning.empty() && result.room.textures.at("deck").rgba[0]==42);
    const auto& p=result.room.parts.front().vertices.front().position;
    assert(p.x==101 && p.y==-5 && p.z==3 && !result.room.builtin);
    tga[20]=73;
    assert(fs::create_directory(game/"Override"));
    save(game/"Override"/"DEcK.Tga",tga);
    assert(saga::loadRoom(root,1,2).room.textures.at("deck").rgba[0]==73);
    makeRoom(game,"Alpha");makeRoom(game,"Bravo");
    save(game/"Alpha.mDL","broken");
    result=saga::loadRoom(root,1,0);
    assert(result.count==3 && result.index==1 && result.room.name=="bravo");
    assert(result.warning.find("Skipped")!=std::string::npos);
    assert(saga::loadRoom(root,1,-1).room.name=="north");
    assert(saga::loadRoom(root,1,0,-1).room.name=="north");
    makeRoom(other,"Second",true);
    result=saga::loadRoom(root,2,1);
    assert(result.count==1 && result.room.name=="second" && result.room.textures.empty());
    fs::remove(other/"Second.mdx");
    expectFailure(root,2);
    makeArchive(dir,other);
    save(other/"deck.tga",tga);
    auto packed=saga::loadRoom(root,2,0);
    assert(packed.room.name=="packed" && packed.warning.empty());
    assert(packed.room.parts.front().vertices.front().position.x==100);
    assert(packed.room.textures.at("deck").rgba[0]==73);
    saga::RoomWalker walker;
    walker.reset(packed.room.walk);
    auto start=walker.eye();
    assert(start.x>100 && start.y>-5 && start.z>4 && start.z<5);
    for(unsigned i=0;i<180;++i)walker.step(1.f/60,0,1,0,0,false);
    auto end=walker.eye();
    assert(end.y>start.y && (end.x-100)+(end.y+5)<8);
    // A layout links matching models, adds a visible backdrop without
    // collision and leaves models in unrelated layouts out of the scene.
    auto annex=buildRoom(false);
    for(unsigned j=0;j<3;++j) {
        number(annex.wok,136+12*j,j==1?100.f:108.f);
        number(annex.wok,140+12*j,j==2?-5.f:3.f);
        number(annex.mdx,20*j,j==1?0.f:8.f);
        number(annex.mdx,20*j+4,j==2?0.f:8.f);
    }
    save(game/"Annex.mdl",annex.mdl);save(game/"Annex.mdx",annex.mdx);
    save(game/"Annex.wok",annex.wok);
    save(game/"Distant.mdl",annex.mdl);save(game/"Distant.mdx",annex.mdx);
    save(game/"area.LyT","roomcount 3\nannex 100 -5 3\nnorth 100 -5 3\ndistant 250 30 0\n");
    auto joined=saga::loadRoom(root,1,-1);
    assert(joined.room.name=="north" && joined.areaRooms==2);
    assert(joined.room.parts.size()==3 && joined.room.walk.size()==2);
    assert(joined.room.startingFaces==1 && joined.room.textures.size()==1);
    walker.reset(joined.room.walk,joined.room.startingFaces);
    for(unsigned j=0;j<90;++j)walker.step(1.f/60,0,1,0,0,false);
    assert((walker.eye().x-100)+(walker.eye().y+5)>8.5f);
    fs::remove_all(root);
    std::cout<<"Brokered streams, disconnects, room discovery, K1/K2 isolation, layouts and textures passed\n";
}
