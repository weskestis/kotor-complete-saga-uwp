// Synthetic, deliberately tiny PC files. No original game data is required.
#include "../core/resources.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;
void require(bool x) {
    if (!x) throw std::runtime_error("Native resource test failed");
}
template<class F> void rejected(F fn) {
    try { fn(); }
    catch (const std::runtime_error&) { return; }
    throw std::runtime_error("Malformed PC resource unexpectedly accepted");
}
struct TempRoot {
    fs::path root = fs::temp_directory_path() /
        ("K1-native-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    TempRoot() { require(fs::create_directory(root)); }
    ~TempRoot() { std::error_code ignored; fs::remove_all(root,ignored); }
};

void save(const fs::path& path, const Bytes& b) {
    std::ofstream out(path,std::ios::binary);
    out.write(reinterpret_cast<const char*>(b.data()),static_cast<std::streamsize>(b.size()));
    out.close();
    require(static_cast<bool>(out));
}
void write32(Bytes& b,std::size_t at,std::uint32_t value) {
    for (unsigned i=0; i<4; ++i) b.at(at+i) = static_cast<std::uint8_t>(value >> (8*i));
}
void word(Bytes& b,unsigned value) {
    b.push_back(static_cast<std::uint8_t>(value));
    b.push_back(static_cast<std::uint8_t>(value>>8));
}
void append(Bytes& b,const std::string& s) {
    b.insert(b.end(),s.begin(),s.end());
}

Bytes table() {
    Bytes b;
    append(b,"2DA V2.b\nValue\tName\t");
    b.push_back(0);
    word(b,3); word(b,0);
    append(b,"7\t8\tA\t");
    for (unsigned off : {0u,3u,6u,3u,11u,15u}) word(b,off);
    word(b,16);
    for (auto s : {"41","-3","****","42x",""}) {
        append(b,s);
        b.push_back(0);
    }
    return b;
}

Bytes dialog() {
    Bytes b;
    append(b,"TLK V3.0");
    b.resize(100);
    write32(b,12,2);
    write32(b,16,100);
    write32(b,20,1);
    write32(b,48,1); write32(b,52,4);
    b.insert(b.end(),{0,0x93,'A',0xe9,0x94});
    return b;
}

Bytes archive() {
    Bytes b;
    append(b,"BIFFV1  ");
    b.resize(52);
    write32(b,8,2); write32(b,16,20);
    const auto payload=table();
    write32(b,20,1u<<20); write32(b,24,52);
    write32(b,28,static_cast<unsigned>(payload.size())); write32(b,32,2017);
    b.insert(b.end(),payload.begin(),payload.end());
    write32(b,36,(1u<<20)+1); write32(b,40,static_cast<unsigned>(b.size()));
    write32(b,44,1); write32(b,48,2010);
    b.push_back(88);
    return b;
}

Bytes key() {
    Bytes b;
    append(b,"KEY V1  ");
    b.resize(88);
    write32(b,8,2); write32(b,12,3); write32(b,16,64);
    for (unsigned i=0; i<2; ++i) {
        const std::string file = i ? "DATA\\2da.BiF" : "data/unused.bif";
        write32(b,64+i*12,static_cast<unsigned>(archive().size()));
        write32(b,68+i*12,static_cast<unsigned>(b.size()));
        write32(b,72+i*12,static_cast<unsigned>(file.size()+1));
        append(b,file);
        b.push_back(0);
    }
    write32(b,20,static_cast<unsigned>(b.size()));
    for (unsigned i=0; i<3; ++i) {
        auto p=b.size();
        append(b,i ? "ClAsSeS" : "absent");
        b.resize(p+16);
        word(b,i==2 ? 2010 : 2017);
        b.resize(p+22);
        write32(b,p+18,i ? (1u<<20)+i-1 : 0);
    }
    return b;
}
} // namespace

void test_resources() {
    const auto src = table();
    const k1::TwoDA a(src);
    require(a.rows()==3 && a.columns()==2 && a.has("nAmE") && !a.has("foo"));
    require(a.label(2)=="A" && a.integer(0,"value")==41 && a.integer(1,"NAME")==-3);
    require(a.integer(1,"value",99)==99 && a.integer(2,"value",99)==99);
    require(a.get(2,"name").empty() && a.integer(2,"name",12)==12);
    rejected([&]{a.get(0,"missing");});
    rejected([&]{a.label(3);});
    for (std::size_t i=0; i<src.size(); ++i)
        rejected([&]{k1::TwoDA t(Bytes(src.begin(),src.begin()+i));});
    for (auto index : {0u,21u,31u,43u,60u}) {
        auto damaged = src;
        damaged.at(index)=0xff;
        rejected([&]{k1::TwoDA t(damaged);});
    }

    TempRoot fixture;
    const auto root=fixture.root;
    const auto keyPath=root/"ChiTiN.KEY", bifPath=root/"2DA.bif", tlkPath=root/"DIALOG.tlk";
    save(keyPath,key());
    save(bifPath,archive());
    save(tlkPath,dialog());
    const k1::Resources db(root);
    require(db.count()==3 && db.table("classes").integer(0,"VaLuE")==41);
    require(db.read("CLASSES",2010)==Bytes{88});
    // Repeated reads from a shared index must return independent buffers.
    const auto reader = [&db] {
        for (unsigned i=0; i<128; ++i) {
            auto copy = db.read("Classes",2010);
            require(copy==Bytes{88});
            copy.front()=0;
        }
    };
    auto other = std::async(std::launch::async,reader);
    reader();
    other.get();
    // A changed archive must not silently return an earlier script. Neither
    // truncate nor a failed validation may leave a stale entry usable.
    const auto stamp = fs::last_write_time(bifPath);
    auto edited = archive();
    edited.back()=99;
    save(bifPath,edited);
    fs::last_write_time(bifPath,stamp-std::chrono::seconds(5));
    require(db.read("classes",2010)==Bytes{99});
    auto truncated = edited;
    truncated.pop_back();
    save(bifPath,truncated);
    fs::last_write_time(bifPath,stamp-std::chrono::seconds(5));
    rejected([&]{db.read("classes",2010);});
    save(bifPath,archive());
    require(db.read("classes",2010)==Bytes{88});
    write32(edited,48,2017);
    save(bifPath,edited);
    fs::last_write_time(bifPath,stamp-std::chrono::seconds(10));
    rejected([&]{db.read("classes",2010);});
    save(bifPath,archive());
    require(db.read("classes",2010)==Bytes{88});
    require(db.text(0)=="\xe2\x80\x9c" "A" "\xc3\xa9\xe2\x80\x9d");
    require(db.text(1).empty() && db.text(0xffffffffu).empty());
    rejected([&]{db.text(2);});
    rejected([&]{db.table("../classes");});
    rejected([&]{db.table("absent");});
    rejected([&]{db.table("unknown");});

    for (auto i : {8u,16u,20u,24u,28u,32u}) {
        auto bad=archive();
        write32(bad,i,0xffffffffu);
        save(bifPath,bad);
        rejected([&]{db.table("classes");});
    }
    for (auto i : {8u,12u,16u,20u,68u,88u}) {
        auto bad=key();
        if (i==88) bad[i+5]='.';
        else write32(bad,i,0xffffffffu);
        save(keyPath,bad);
        rejected([&]{k1::Resources invalid(root);});
    }
    save(keyPath,key());
    for (auto i : {8u,12u,16u,48u,52u}) {
        auto bad=dialog();
        write32(bad,i,0xffffffffu);
        save(tlkPath,bad);
        rejected([&]{k1::Resources invalid(root);});
    }
    save(tlkPath,dialog());
    fs::create_directory(root/"DaTa");
    save(root/"DaTa"/"2Da.BiF",archive());
    require(k1::Resources(root).table("classes").integer(0,"value")==41);
    fs::create_directory(root/"oVERRide");
    auto mod=src;
    mod[mod.size()-16]='9';
    save(root/"oVERRide"/"CLASSES.2da",mod);
    const k1::Resources patched(root);
    require(patched.table("classes").integer(0,"value")==91);
    require(patched.read("classes",2010)==Bytes{88});
    const auto loose = root/"oVERRide"/"CLASSES.ncs";
    save(loose,Bytes{17});
    const k1::Resources withScript(root);
    require(withScript.read("classes",2010)==Bytes{17});
    save(loose,Bytes{19});
    require(withScript.read("classes",2010)==Bytes{19});
    save(root/"oVERRide"/"CLASSES.2da",Bytes{1,2,3});
    rejected([&]{patched.table("classes");});
}
