// SPDX-License-Identifier: GPL-2.0-or-later
// Build with g++ -std=c++17 -Wall -Wextra -Werror pc/import_test.cpp -lz -o import_test
// CI: ./import_test <new-temp-directory>
// Local private test: ./import_test --import <folder-containing-packs> <new-state-folder>
#include "k1_import.hpp"
#include <iostream>
#include <random>
#include <sstream>

namespace fs = std::filesystem;
using k1pc::bundle::require;
using k1pc::importIfPresent;
using Bytes = std::string;

static void number(Bytes& data, std::uint64_t v, unsigned n) {
    while (n--) {
        data.push_back(static_cast<char>(v & 255));
        v >>= 8;
    }
}
static std::uint32_t crc(const Bytes& s) {
    return static_cast<std::uint32_t>(crc32(0,reinterpret_cast<const Bytef*>(s.data()),
                                           static_cast<uInt>(s.size())));
}
static Bytes deflated(const Bytes& raw) {
    uLongf len = compressBound(raw.size());
    Bytes buffer(len,' ');
    require(compress(reinterpret_cast<Bytef*>(buffer.data()), &len,
                     reinterpret_cast<const Bytef*>(raw.data()), raw.size()) == Z_OK,
            "Compression error");
    return buffer.substr(2,len-6);  // zlib header and checksum removed for raw deflate
}
static void emit(const fs::path& p, const Bytes& s) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p,std::ios::binary);
    f.write(s.data(),static_cast<std::streamsize>(s.size()));
    f.close();
    require(bool(f),"Cannot write test fixture.");
}
static Bytes readFile(const fs::path& p) {
    std::ifstream src(p,std::ios::binary);
    require(bool(src),"Expected file " + p.string());
    return {std::istreambuf_iterator<char>(src),std::istreambuf_iterator<char>()};
}
template<class F>
static void refused(F f, const std::string& test) {
    try { f(); } catch (const std::runtime_error&) { return; }
    throw std::runtime_error("Incorrectly accepted " + test);
}
static void fixture(const fs::path& base, const std::string& noisy, bool single,
                    const std::string& name = "data/test.bin", int badSize = 0,
                    const std::string& empty = "Override/empty.bin") {
    std::vector<std::string> entries = {
        "Mss32.dll", name, "chitin.key","binkw32.dll","dialog.tlk","modules/end_m01aa.rim",
        "modules/end_m01aa_s.rim","modules/sta_m45ad_s.rim","data/models.bif","data/2da.bif",
        "data/sounds.bif","data/templates.bif","data/scripts.bif","TexturePacks/swpc_tex_gui.erf",
        "TexturePacks/swpc_tex_tpa.erf","movies/hspace.bik","movies/01a.bik","streammusic/57.wav",
        "streammusic/al_en_rmmtarlrg.wav","Override/empty.bin","swkotor.exe"
    };
    Bytes index, payload;
    number(index,entries.size(),4);
    for (const auto& path : entries) {
        const Bytes raw = path == name ? noisy : path == empty ? "" : path;
        const auto compressed = deflated(raw);
        number(index,path == name && badSize ? 1 : raw.size(),8);
        number(index,compressed.size(),8);
        number(index,crc(raw),4);
        number(index,path.size(),2);
        index += path;
        payload += compressed;
    }
    unsigned count = single ? 1 : 3;
    for (unsigned i = 1; i <= count; ++i) {
        Bytes vol = "K1PACK01";
        const auto from = (i-1)*payload.size()/count, to = i*payload.size()/count;
        number(vol,i,2); number(vol,count,2); number(vol,index.size(),4);
        number(vol,crc(index),4); number(vol,to-from,8);
        if (i == 1) vol += index;
        vol.append(payload,from,to-from);
        emit(base/k1pc::bundle::partName(i,single),vol);
    }
}

static void recovery(const fs::path& root) {
    std::ostringstream log;
    const auto pkg = root/"update", state = root/"resume", game = state/"KOTOR1_PC";
    const auto marker = game/".k1-importing", temp = game/".k1-unpacking";
    auto attempt = [&]() { return importIfPresent(state,pkg,log); };
    for (const auto* empty : {"swkotor.exe","chitin.key","data/models.bif"}) {
        fixture(pkg,"payload",true,"data/test.bin",0,empty);
        refused(attempt,std::string("empty required file ") + empty);
        require(!fs::exists(game),"Faulty index created a game folder.");
    }
    fixture(pkg,"payload",true);
    emit(temp,"unrelated");
    refused(attempt,"unowned temporary file");
    emit(marker,"K1PA");
    refused(attempt,"partial marker with an unowned temporary file");
    emit(marker,"K1PACK01\nwrong");
    refused(attempt,"invalid import marker");
    require(readFile(temp) == "unrelated","Unowned temporary file was removed.");
    fs::remove(temp);
    for (const auto* prefix : {"","K1PA"}) {
        emit(marker,prefix);
        require(attempt() && !fs::exists(marker) && readFile(game/"data/test.bin") == "payload",
                "Interrupted marker creation was not recoverable.");
    }
    // Simulate a valid install without shipping game data. An app update must
    // skip unpacking even if a different bundled pack is now present.
    for (auto part : k1pc::gameParts) fs::resize_file(game/part.path,part.size);
    emit(game/"saves/Slot1.sav","save");
    emit(game/"swkotor.ini","user settings");
    emit(game/"Override/empty.bin","mod");
    fixture(pkg,"changed",true);
    require(!attempt() && readFile(game/"saves/Slot1.sav") == "save" &&
            readFile(game/"swkotor.ini") == "user settings" &&
            readFile(game/"Override/empty.bin") == "mod" &&
            readFile(game/"data/test.bin") == "payload","Update modified an existing install.");
    fs::remove(pkg/"KOTOR1.k1pack");
    emit(marker,"K1PACK01\n");
    refused(attempt,"unfinished install with no pack");
    const auto other = state/"game";
    fs::rename(game,other);
    fs::remove(other/".k1-importing");
    emit(marker,"K1PACK01\n");
    require(!attempt() && k1pc::locate(state) == other && fs::exists(marker),
            "Interrupted import blocked a complete manual install.");
}

static void tests(const fs::path& root) {
    std::ostringstream log;
    const auto pkg = root/"pkg", state = root/"state", target = state/"KOTOR1_PC";
    fs::create_directory(pkg);
    fs::create_directory(state);
    require(!importIfPresent(state,pkg,log),"No game pack should be imported.");
    Bytes noisy(3*1024*1024,' ');
    std::mt19937 gen(1234);
    for (auto& c : noisy) c = static_cast<char>(gen());
    fixture(pkg,noisy,false);
    auto first = pkg/"KOTOR1_01.k1pack", second = pkg/"KOTOR1_02.k1pack";
    auto attempt = [&]() { importIfPresent(state,pkg,log); };
    fs::rename(first,pkg/"save1");
    refused(attempt,"missing first volume");
    fs::rename(pkg/"save1",first);
    auto vol = readFile(second);
    fs::remove(second);
    refused(attempt,"missing second volume");
    emit(second,vol.substr(0,vol.size()-1));
    refused(attempt,"truncated volume");
    vol[16] ^= 2;
    emit(second,vol);
    refused(attempt,"mismatched pack");
    vol[16] ^= 2;
    require(!fs::exists(target),"Incomplete pack must not create destination.");
    emit(target/"saves/Keep.sav","save");
    emit(target/"swkotor.ini","settings");
    vol[1024] ^= 1;
    emit(second,vol);
    refused(attempt,"corrupted stream");
    require(!fs::exists(target/"data/test.bin"),"Corrupted output must not be published.");
    vol[1024] ^= 1;
    emit(second,vol);
    require(readFile(target/"Mss32.dll") == "Mss32.dll","Prior file did not install.");
    emit(target/"Mss32.dll","different");
    refused(attempt,"replacing partial game file");
    require(readFile(target/"Mss32.dll") == "different","Partial game file lost.");
    emit(target/"Mss32.dll","Mss32.dll");
    refused([&]() { importIfPresent(state,pkg,log,[](int p,const std::string&) {
        if (p >= 10) throw std::runtime_error("Interrupted");
    }); },"interrupted install");
    require(!fs::exists(target/"swkotor.exe"),"Executable should be installed last.");
    int last = -1;
    require(importIfPresent(state,pkg,log,[&](int p, const std::string&) {
        require(p >= last && p <= 100,"Invalid progress");
        last = p;
    }),"Resume failed");
    require(last == 100 && readFile(target/"data/test.bin") == noisy &&
            readFile(target/"saves/Keep.sav") == "save" && readFile(target/"swkotor.ini") == "settings" &&
            readFile(target/"Override/empty.bin").empty() && !fs::exists(target/".k1-importing") &&
            !fs::exists(target/".k1-unpacking"),"Resume failed validation.");
    // Verify skipping a completed file spanning all three volumes on resume.
    fs::remove(target/"swkotor.exe");
    emit(target/".k1-importing","K1PACK01\n");
    emit(target/".k1-unpacking","partial exe");
    require(importIfPresent(state,pkg,log) && readFile(target/"swkotor.exe") == "swkotor.exe" &&
            !fs::exists(target/".k1-unpacking"),"Resume across multiple volumes failed.");
    auto local = root/"local";
    fixture(local,noisy,true);
    auto disk = local/"KOTOR1.k1pack";
    auto single = readFile(disk);
    single[45] ^= 1;
    emit(disk,single);
    refused([&]() { importIfPresent(local,pkg,log); },"corrupt manifest");
    single[45] ^= 1;
    emit(disk,single);
    require(importIfPresent(local,pkg,log) && readFile(local/"KOTOR1_PC/data/test.bin") == noisy,
            "Single LocalState import failed.");
    for (const char* path : {"data/../../escape", "/root", "data/foo:C", "data/a./x", "data/DOS~1/x",
                              "data/aux.wav","data/con .abc","data/foo\\bar", "data/","data/./foo",
                              "saves/slot.sav","swkotor.ini","data/MODELS.BIF","data/models.bif/child"}) {
        fixture(local,"test",true,path);
        refused([&]() { k1pc::bundle::Reader r(local,true); },path);
    }
    fixture(local,"test",true,"data/chunk",1);
    refused([&]() { importIfPresent(local,pkg,log); },"overflowing output");
    recovery(root);
#ifndef _WIN32
    auto linkstate = root/"links";
    fs::create_directories(linkstate/"KOTOR1_PC");
    fs::create_directory_symlink(pkg,linkstate/"KOTOR1_PC/data");
    refused([&]() { importIfPresent(linkstate,pkg,log); },"symlink escape");
    require(!fs::exists(pkg/"test.bin"),"Link escape wrote outside the install directory.");
#endif
}
int main(int argc, char** argv) {
    try {
        if (argc == 4 && std::string(argv[1]) == "--import") {
            const auto source = fs::absolute(argv[2]), state = fs::absolute(argv[3]);
            require(fs::create_directory(state),"Use a new directory for the import test");
            require(importIfPresent(state,source,std::cout),"No pack found");
            require(k1pc::locate(state) == state/"KOTOR1_PC","Game validation failed.");
            require(!importIfPresent(state,source,std::cout),"Unwanted reinstallation.");
            std::cout << "Validated Xbox game layout and repeat launch.\n";
            return 0;
        }
        if (argc != 2) return 2;
        const auto root = fs::absolute(argv[1]);
        require(fs::create_directory(root),"Use a fresh test directory");
        tests(root);
        fs::remove_all(root);
        std::cout << "Single, split, missing parts, CRC, resume, updates and path tests passed.\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
