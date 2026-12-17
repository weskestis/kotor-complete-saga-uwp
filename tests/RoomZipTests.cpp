// SPDX-License-Identifier: GPL-3.0-or-later
#include "RoomZip.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <fstream>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace {
using namespace saga;
using U32=std::uint32_t;

void put(std::string& data,std::size_t offset,U32 n,unsigned bytes=4) {
    for(unsigned i=0;i<bytes;++i)data.at(offset+i)=static_cast<char>(n>>(8*i));
}

// Tiny synthetic STORE archive. For very large entries the stream below
// inserts a virtual hole in the first payload, keeping this fixture small.
std::string zip(const std::vector<std::string>& names,U32 descriptor=0,U32 hole=0) {
    std::string local,central;
    constexpr U32 crc=0xcbf43926u; // "123456789"
    for(const auto& name:names) {
        const U32 padding=local.empty()?hole:0;
        const auto len=static_cast<U32>(name.size());
        const U32 size=name.back()=='/'?0u:9u+padding;
        std::string h(30,0),c(46,0);
        put(h,0,0x04034b50);put(c,0,0x02014b50);put(c,4,20,2);
        put(h,4,20,2);put(c,6,20,2);
        const auto flags=descriptor?0x808u:0u;
        put(h,6,flags,2);put(c,8,flags,2);
        put(h,26,len,2);put(c,28,len,2);
        put(c,16,size?crc:0);put(c,20,size);put(c,24,size);
        if(!descriptor)h.replace(14,12,c,16,12);
        put(c,42,static_cast<U32>(local.size())+hole-padding);
        local+=h+name;
        if(size)local+="123456789";
        if(descriptor==2)local+="PK\x07\x08";
        if(descriptor)local+=c.substr(16,12);
        central+=c+name;
    }
    std::string end(22,0);
    put(end,0,0x06054b50);put(end,8,static_cast<U32>(names.size()),2);
    put(end,10,static_cast<U32>(names.size()),2);
    put(end,12,static_cast<U32>(central.size()));
    put(end,16,static_cast<U32>(local.size())+hole);
    return local+central+end;
}

GameFile makeFile(std::string bytes,const std::string& name="rooms/PACK.Zip") {
    return {name,[bytes=std::move(bytes)]{return std::make_unique<std::istringstream>(bytes);}};
}
template<class F> void fails(F fn,const std::string& message={}) {
    try {fn();}
    catch(const std::runtime_error& e) {
        assert(*e.what() && std::string(e.what()).find(message)!=std::string::npos);
        return;
    }
    assert(false);
}
void rejected(const std::string& bytes,const std::string& message={}) {
    GameFiles files{{makeFile(bytes)}};
    fails([&]{appendRoomZips(files,1);},message);
    assert(files.files.size()==1);
}

void paths() {
    auto bytes=zip({"KOTOR1/","kOtOr1/Chitin.Key","KOTOR1/data/MODELS.BIF",
        "KoToR2/a.MDL","Rooms/B.mdx","Override\\C.Wok","TexturePacks/a.erf",
        "test.tpc","test.TGA","test.LYT","readme.txt","extra/a.bif",
        "Rooms/deeper/no.mdl","nested.zip"});
    put(bytes,bytes.size()-2,7,2);
    bytes+="comment";
    GameFiles files{{makeFile(bytes,"main.ZIP"),makeFile("bad","Override/no.zip")}};
    appendRoomZips(files,1);
    const std::vector<std::string> expected{"Chitin.Key","data/MODELS.BIF","Rooms/B.mdx",
        "Override/C.Wok","TexturePacks/a.erf","test.tpc","test.TGA","test.LYT"};
    assert(files.files.size()==expected.size()+2);
    for(std::size_t i=0;i<expected.size();++i)assert(files.files[i+2].path.generic_string()==expected[i]);
    appendRoomZips(files,1);
    assert(files.files.size()==expected.size()+2);
    GameFiles other{{makeFile(bytes)}};
    appendRoomZips(other,2);
    assert(other.files.size()==expected.size() && other.files[1].path=="a.MDL");
    rejected(zip({"KOTOR2/test.mdl"}),"matching");
    rejected(zip({"extra/t.mdl","inner.zip","a.exe"}),"matching");
    rejected(zip({"A.mdl","KOTOR1/a.MDL"}),"Duplicate");
    for(auto name:{"../bad.mdl","foo/../bad.mdl","/x.mdl","\\x.mdl","C:hi.mdl",
                   ".\\file.mdl","KOTOR1//file.mdl","data/.. /x.mdl","x.mdl:ads.mdl"})
        rejected(zip({"ok.mdx",name}),"Unsafe");
    rejected(zip({std::string("bad\0.mdl",8)}),"Unsafe");
}

void views() {
    for(unsigned descriptor:{0u,1u,2u}) {
        GameFiles files{{makeFile(zip({"a.mdl","a.mdx"},descriptor))}};
        appendRoomZips(files,1);
        assert(files.files.size()==3);
        auto open=files.files[1].open;
        files.files.clear();
        auto a=open(),b=open();
        assert(a->tellg()==0 && a->peek()=='1' && a->peek()=='1');
        assert(a->get()=='1' && a->tellg()==1 && b->get()=='1');
        assert(a->seekg(-2,std::ios::end).tellg()==7 && a->get()=='8');
        assert(a->seekg(-4,std::ios::cur).get()=='5' && b->get()=='2');
        assert(a->seekg(0,std::ios::end).tellg()==9);
        assert(!a->seekg(1,std::ios::cur));
        a->clear();
        assert(!a->seekg(-10,std::ios::end));
        a->clear();
        assert(!a->seekg(-1,std::ios::beg));
        a->clear();
        char data[12]{};
        a->seekg(0).read(data,12);
        assert(a->eof() && a->gcount()==9 && std::string(data)=="123456789");
        a->clear();a->seekg(9);
        assert(a->get()==std::char_traits<char>::eof());
    }
    auto bytes=zip({"a.mdl"});
    GameFiles files{{{"pack.zip",[&]{return std::make_unique<std::istringstream>(bytes);}}}};
    appendRoomZips(files,1);
    bytes[35]='x';
    fails([&]{files.files[1].open();},"CRC");
    bytes.pop_back();
    fails([&]{files.files[1].open();},"changed");
    bytes.clear();
    fails([&]{files.files[1].open();});
}

void badArchives() {
    const auto good=zip({"a.mdl"});
    const auto central=good.find("PK\x01\x02");
    const auto end=good.size()-22;
    for(std::size_t n=0;n<good.size();++n)rejected(good.substr(0,n));
    auto bad=[&](std::size_t offset,U32 value,unsigned len=4,const std::string& message="") {
        auto bytes=good;
        put(bytes,offset,value,len);
        rejected(bytes,message);
    };
    bad(0,0);bad(6,8,2);bad(8,8,2);bad(14,0);bad(18,100);bad(22,0);
    bad(26,0xffff,2);bad(28,5000,2);bad(30,'B',1);
    bad(central,0);bad(central+8,1,2,"stored");bad(central+10,8,2,"stored");
    bad(central+20,0);bad(central+28,300,2);bad(central+34,1,2);bad(central+40,0xa000,2);
    bad(central+42,0xfffffffe);bad(central+42,0xffffffff,4,"ZIP64");
    bad(end,0);bad(end+4,1);bad(end+8,0xffffffff);bad(end+12,0xffffffff);
    bad(end+16,1);bad(end+20,1,2);
    auto descriptor=zip({"a.mdl"},2);
    descriptor[descriptor.find("PK\x01\x02")-1]=1;
    rejected(descriptor);
    auto overlap=zip({"a.mdl","b.mdl"});
    const auto c=overlap.find("PK\x01\x02");
    put(overlap,18,10);put(overlap,22,10);put(overlap,c+20,10);put(overlap,c+24,10);
    rejected(overlap);
    GameFiles files{{makeFile("broken"),makeFile(good,"other.zip")}};
    appendRoomZips(files,1);
    assert(files.files.size()==3 && files.files.back().open()->get()=='1');
    GameFiles loose{{makeFile("broken"),makeFile("loose","A.MDL"),makeFile(good)}};
    appendRoomZips(loose,1);
    assert(loose.files.size()==3 && loose.files[1].open()->get()=='l');
    GameFiles absent{{{"gone.zip",{}}}};
    fails([&]{appendRoomZips(absent,1);},"unavailable");
    GameFiles empty;
    appendRoomZips(empty,2);
    fails([&]{appendRoomZips(empty,0);});
}

// This source refuses reads in the hole. Any attempt to copy or CRC the
// entire BIF fails, while seeks to both ends and to a second file work.
constexpr U32 hole=0xb0000000u;
struct SparseBuffer final:std::streambuf {
    const std::string& data;
    std::streamoff pos{},length;
    explicit SparseBuffer(const std::string& bytes)
        :data(bytes),length(static_cast<std::streamoff>(bytes.size())+hole) {}
    pos_type seekoff(off_type off,std::ios_base::seekdir dir,std::ios_base::openmode) override {
        const auto base=dir==std::ios::beg?0:dir==std::ios::end?length:pos;
        if(off < -base || off>length-base)return pos_type(-1);
        pos=base+off;
        return pos_type(pos);
    }
    std::streamsize xsgetn(char* dst,std::streamsize n) override {
        constexpr std::streamoff cut=30+10+4; // header, "models.bif", "1234"
        if(n<0 || n>length-pos || (pos<cut+hole && pos+n>cut))return 0;
        data.copy(dst,static_cast<std::size_t>(n),static_cast<std::size_t>(pos>=cut?pos-hole:pos));
        pos+=n;
        return n;
    }
};
struct SparseFile final:std::istream {
    SparseBuffer buffer;
    explicit SparseFile(const std::string& data):std::istream(nullptr),buffer(data){rdbuf(&buffer);}
};
void largeArchive() {
    const auto bytes=zip({"models.bif","chitin.key"},0,hole);
    GameFiles files{{{"large.zip",[&]{return std::make_unique<SparseFile>(bytes);}}}};
    appendRoomZips(files,1);
    assert(files.files.size()==3);
    auto bif=files.files[1].open();
    assert(bif->get()=='1');
    assert(bif->seekg(0,std::ios::end).tellg()==hole+9);
    assert(bif->seekg(-1,std::ios::end).get()=='9');
    assert(files.files[2].open()->get()=='1');
}
}
int main() {
    // Exercise the real Device Portal directory scan and arbitrary ZIP name.
    namespace fs=std::filesystem;
    auto folder=fs::temp_directory_path()/("saga-mount-"+std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()))/"KOTOR1";
    assert(fs::create_directories(folder));
    const auto data=zip({"KOTOR1/Rooms/first.mdl","KOTOR2/Rooms/second.mdl"});
    auto archive=folder/"Uploaded (1).ZIP";
    {std::ofstream file(archive,std::ios::binary);file.write(data.data(),data.size());assert(file);}
    auto mounted=localGameFiles(folder);
    assert(mounted.files.size()==2 && mounted.files.back().path.generic_string()=="Rooms/first.mdl");
    assert(mounted.files.back().open()->get()=='1');
    const auto state=folder.parent_path();
    std::string log;
    assert(portalGameFiles(state,1,&log).files.size()==2 && log.find("Uploaded (1)")!=std::string::npos);
    assert(portalGameFiles(state,2).files.empty());
    const auto target=folder/"KOTOR1_Prologue.zip";
    fs::rename(archive,target);
    assert(portalGameFiles(state,1).files.back().open()->get()=='1');
    for(const auto& location:{state/"KOTOR1_Prologue (1).zip",folder/"Rooms"/"copy.zip",
        folder/"Downloads"/"phone.zip.bin",folder/"KOTOR1"/"Data"/"duplicate.zip",
        folder/"download",folder/"KOTOR1_Prologue.bin"}) {
        fs::create_directories(location.parent_path());
        fs::rename(target,location);
        const auto files=portalGameFiles(state,1);
        assert(files.files.size()==2 && files.files.back().open()->get()=='1');
        assert(files.files.back().path.generic_string()=="Rooms/first.mdl");
        assert(portalGameFiles(state,2).files.empty());
        fs::rename(location,target);
    }
    fs::rename(target,archive);
    {std::ofstream f(target,std::ios::binary);f<<"truncated";}
    assert(portalGameFiles(state,1).files.back().open()->get()=='1');
    fs::remove(archive);
    fails([&]{portalGameFiles(state,1);},"9 bytes");
    fs::rename(target,folder/"upload.part");
    assert(portalGameFiles(state,1).roomHint.find("unfinished")!=std::string::npos);
    fs::remove(folder/"upload.part");
    assert(portalGameFiles(state,1).roomHint.find("No ZIP")!=std::string::npos);
    fs::create_directories(folder/"KOTOR1"/"Rooms");
    {std::ofstream f(folder/"KOTOR1"/"Rooms"/"first.mdl");f<<"test";}
    assert(portalGameFiles(state,1).files.at(0).path.generic_string()=="Rooms/first.mdl");
    fails([&]{portalGameFiles(state,0);});
    fs::remove_all(folder.parent_path());
    fails([&]{mounted.files.back().open();});
    paths();
    views();
    badArchives();
    largeArchive();
    std::cout<<"Room ZIP tests passed\n";
}
