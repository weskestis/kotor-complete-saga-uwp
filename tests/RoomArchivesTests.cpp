// SPDX-License-Identifier: GPL-3.0-or-later
#include "RoomArchives.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace fs=std::filesystem;
using U32=std::uint32_t;
using Blob=std::string;

namespace {
void put(Blob& data,std::size_t pos,U32 value,unsigned bytes=4) {
    for(unsigned i=0;i<bytes;++i)data.at(pos+i)=static_cast<char>((value>>(8*i))&255u);
}
void writeFile(const fs::path& path,const Blob& data) {
    std::ofstream out(path,std::ios::binary);
    assert(out.write(data.data(),static_cast<std::streamsize>(data.size())));
}
template<class Test> void fails(Test test) {
    try {test();assert(false);}
    catch(const std::runtime_error& e){assert(*e.what());}
}
struct KeyRow {std::string name;U32 type,archive,ordinal;};
Blob keyFile(const std::vector<std::string>& paths,const std::vector<KeyRow>& keys) {
    constexpr U32 files=68;
    Blob data(files+paths.size()*12,0);
    data.replace(0,8,"KEY V1  ");
    put(data,8,U32(paths.size())); put(data,12,U32(keys.size())); put(data,16,files);
    for(std::size_t i=0;i<paths.size();++i) {
        const auto pos=files+i*12;
        put(data,pos+4,U32(data.size()));
        put(data,pos+8,U32(paths[i].size()+1),2);
        data+=paths[i];data+='\0';
    }
    put(data,20,U32(data.size()));
    for(const auto& k:keys) {
        auto pos=data.size();data.resize(pos+22);
        assert(k.name.size()<=16);
        data.replace(pos,k.name.size(),k.name);put(data,pos+16,k.type,2);
        put(data,pos+18,(k.archive<<20)|k.ordinal);
    }
    return data;
}
Blob bifFile(const std::vector<std::pair<U32,std::string>>& resources) {
    constexpr U32 table=24;
    Blob data(table+16*resources.size(),0);
    data.replace(0,8,"BIFFV1  ");put(data,8,U32(resources.size()));put(data,16,table);
    for(std::size_t i=0;i<resources.size();++i) {
        const auto pos=table+16*i;
        put(data,pos,U32(i)); put(data,pos+4,U32(data.size()));
        put(data,pos+8,U32(resources[i].second.size()));put(data,pos+12,resources[i].first);
        data+=resources[i].second;
    }
    return data;
}
}

int main() {
    using namespace saga;
    auto root=fs::temp_directory_path()/("saga-archives-"+std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    assert(fs::create_directory(root));
    auto key=root/"ChiTin.KeY", models=root/"MODELS.bif", data=root/"DaTa";
    auto layouts=data/"layouts.BIF";
    assert(findArchiveRooms(root).empty());
    assert(fs::create_directory(data));
    // Nonzero BIF number, interleaved resource types, mixed-case names, a
    // missing model, out-of-range rows, and exact 16-byte names.
    const std::vector<KeyRow> entries{
        {"FIRST",2016,1,3},{"First",2002,1,2},{"first",3008,1,0},
        {"absent",2002,0,0},{"lost",3008,5,0},{"junk",3008,1,66},
        {"level",3000,2,0},{"z123456789abcdef",2002,1,4},
        {"Z123456789abcdef",3008,1,5},{"z123456789ABCDEF",2016,1,6}
    };
    const auto keyData=keyFile({"data/other.bif","DATA\\models.BIF","DATA/layouts.BIF"},entries);
    const auto bif=bifFile({{3008,"X"},{7,"noise"},{2002,"D"},{2016,"F"},
                             {2002,"d"},{3008,"x"},{2016,"f"}});
    writeFile(key,keyData);
    assert(findArchiveRooms(root).empty());
    writeFile(models,bif);
    auto rooms=findArchiveRooms(root);
    assert(rooms.size()==2 && rooms[0].name=="first" && !rooms[0].hasLayout);
    assert(rooms[1].name=="z123456789abcdef");
    auto payload=readArchiveRoom(rooms[0]);
    assert(payload.mdl.size()==1 && payload.mdl[0]=='D' && payload.mdx[0]=='X' && payload.wok[0]=='F');
    const auto lyt=bifFile({{3000,"# test\r\nbeginlayout\r\n  RoomCount 2\r\n First 14.25 -10 1e1\r\n other 0 0 0\r\n doorhookcount 0\r\nendlayout\r\n"}});
    writeFile(layouts,lyt);
    rooms=findArchiveRooms(root);
    assert(rooms[0].hasLayout && rooms[0].x==14.25f && rooms[0].y==-10 && rooms[0].z==10);
    assert(!rooms[1].hasLayout);
    fs::rename(models,data/models.filename());
    fails([&]{readArchiveRoom(rooms[0]);});
    models=data/models.filename();
    rooms=findArchiveRooms(root);
    assert(rooms.size()==2 && readArchiveRoom(rooms[1]).wok[0]=='f');
    writeFile(layouts,"broken");
    assert(findArchiveRooms(root).size()==2);
    // Partial, replaced, and malformed payloads.
    auto bad=bif;put(bad,24+2*16+4,0xfffffffdu);put(bad,24+2*16+8,24);
    writeFile(models,bad);
    fails([&]{readArchiveRoom(rooms[0]);});
    assert(findArchiveRooms(root).size()==1);
    for(U32 i: {0u,1u,2u,3u}) {
        bad=bif;
        if(i==0)put(bad,8,0xffffffffu);
        if(i==1)put(bad,16,0xffffffffu);
        if(i==2)put(bad,12,1);
        if(i==3)bad[0]='B',bad[2]='X';
        writeFile(models,bad);
        assert(findArchiveRooms(root).empty());
    }
    bad=bif;put(bad,24+2*16+12,2016);
    writeFile(models,bad);
    assert(findArchiveRooms(root).size()==1);
    bad=bif;put(bad,24+2*16+4,24);
    writeFile(models,bad);
    assert(findArchiveRooms(root).size()==1);
    writeFile(models,bif.substr(0,20));
    assert(findArchiveRooms(root).empty());
    fails([&]{readArchiveRoom(rooms[0]);});
    fails([&]{readArchiveRoom(ArchiveRoom{});});
    writeFile(models,bif);
    for(const auto& unsafe:{"../models.bif","data/../models.bif","C:\\data\\models.bif","/models.bif"}) {
        writeFile(key,keyFile({"unused",unsafe},entries));
        assert(findArchiveRooms(root).empty());
    }
    writeFile(key,keyData);
    auto linkTarget=root/"outside.bin";
    fs::rename(models,linkTarget);
    std::error_code ec;
    fs::create_symlink(linkTarget,models,ec);
    if(!ec) {
        assert(findArchiveRooms(root).empty());
        fails([&]{readArchiveRoom(rooms[0]);});
        fs::remove(models);
    }
    fs::rename(linkTarget,models);
    for(auto pos:{0,8,12,16,20}) {
        bad=keyData;put(bad,pos,0xffffffffu);writeFile(key,bad);
        fails([&]{findArchiveRooms(root);});
    }
    writeFile(key,keyData.substr(0,keyData.size()-1));
    fails([&]{findArchiveRooms(root);});
    // A model and its walkmesh may be indexed in different BIFs.
    writeFile(key,keyFile({"models.bif","data/second.bif"},{
        {"one",2002,0,2},{"one",3008,0,0},{"one",2016,1,0}}));
    writeFile(root/"Second.BIF",bifFile({{2016,"W"}}));
    rooms=findArchiveRooms(root);
    assert(rooms.size()==1 && readArchiveRoom(rooms[0]).wok[0]=='W');
    fs::remove_all(root);
    std::cout<<"PC KEY / BIF room indices, LYT offsets, missing files and bounded reads passed\n";
}
