// SPDX-License-Identifier: GPL-2.0-or-later
// g++ -std=c++17 tests/boarding_test.cpp -o test-boarding
// For a private installation add -DK1_BOARDING_OPENSSL and -lcrypto,
// then pass its directory to the test binary. Only scratch copies are written.
#include "../pc/k1_boarding.hpp"
#include "../pc/k1_serum.hpp"
#include <iostream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#ifdef K1_BOARDING_OPENSSL
#include <openssl/sha.h>
#endif

namespace fs=std::filesystem;
static void check(bool condition,const char* message) {
    if (!condition) throw std::runtime_error(message);
}
struct Scratch {
    fs::path game=fs::temp_directory_path()/
        ("k1-boarding-test-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Scratch() { check(fs::create_directory(game),"scratch directory exists"); }
    ~Scratch() { std::error_code error; fs::remove_all(game,error); }
};
static std::string readFile(const fs::path& path) {
    std::ifstream file(path,std::ios::binary);
    check(bool(file),"cannot read fixture");
    return std::string(std::istreambuf_iterator<char>(file),{});
}
static void writeFile(const fs::path& path,const std::string& data) {
    std::ofstream file(path,std::ios::binary);
    file<<data;
    file.close();
    check(bool(file),"cannot create fixture");
}
#ifdef K1_BOARDING_OPENSSL
static bool digestMatches(const fs::path& file,const char* hex) {
    const std::string data=readFile(file);
    unsigned char digest[SHA256_DIGEST_LENGTH]{};
    if (!SHA256(reinterpret_cast<const unsigned char*>(data.data()),data.size(),digest)) return false;
    constexpr const char* digits="0123456789abcdef";
    for (unsigned char b : digest)
        if (*hex++!=digits[b>>4] || *hex++!=digits[b&15]) return false;
    return *hex==0;
}
#endif
int main(int argc,char** argv) {
    Scratch scratch;
    const auto game=scratch.game, modules=game/"modules", dir=game/"Override";
    const auto rim=modules/"end_m01aa_s.rim", serum=dir/"hasserum.ncs", target=dir/"k_pend_cut2_2.ncs";
    const char* stock[]={"swkotor.exe","dialog.tlk","chitin.key","patch.erf",
        "modules/end_m01aa.rim","modules/end_m01aa_s.rim","modules/tar_m04aa.rim","modules/tar_m04aa_s.rim"};
    fs::create_directory(modules);
    for (auto name:stock) writeFile(game/name,"fixture");
    // Synthetic bytes at the stock location. Only the timing operand may change.
    std::string source(560,'x');
    source.replace(268,11,"\x04\x04\x3e\xcc\xcc\xcd\x05\0\0\x07\x02",11);
    source.replace(359,11,"\x04\x04\x3d\xcc\xcc\xcd\x05\0\0\x07\x02",11);
    const auto original=std::string(695480,'-')+source;
    auto expected=source;
    expected.replace(270,4,4,'\0');
    std::ostringstream log;
    auto install=[&](auto matches,bool success=false) {
        log.str("");
        check(k1pc::repairBoardingCutscene(game,log,matches)==success,"unexpected installation result");
        check(!log.str().empty(),"no status reported");
        for (const auto& entry:fs::directory_iterator(game))
            check(entry.path().filename().string().find(".k1-boarding-")!=0,"leaked staging file");
    };
    auto accept=[](const fs::path&,const char*) { return true; };
    install(accept); // short RIM
    auto bad=original;
    bad[695480+272]='X';
    writeFile(rim,bad);
    install(accept);
    writeFile(rim,original);
    for (auto name:stock)
        install([&](const fs::path& p,const char*) { return p!=game/name; });
    install([&](const fs::path& p,const char*) { return p.filename()!=target.filename(); });
    install([](const fs::path&,const char* digest) {
        return std::string(digest)!="37c6b0c4cc3d249060e99134719a4b159c25b69b4f1492b1c42bf785a740e079";
    });
    install([&](const fs::path& p,const char*) {
        if (p.filename()==target.filename()) throw std::runtime_error("hash error");
        return true;
    });
    check(!fs::exists(dir),"published failed patch");
    writeFile(modules/"other.MoD","custom");
    install(accept);
    fs::remove(modules/"other.MoD");
    writeFile(game/"other.MOD","custom");
    install(accept);
    fs::remove(game/"other.MOD");
    writeFile(modules/"extra.rim","custom");
    install(accept);
    fs::remove(modules/"extra.rim");
    fs::create_directory(game/"override");
    install(accept);
    fs::remove(game/"override");
    writeFile(dir,"user file");
    install(accept);
    check(readFile(dir)=="user file","changed user file");
    fs::remove(dir);
    fs::create_directory(dir);
    install(accept);
    writeFile(serum,std::string(113,'s'));
    install([&](const fs::path& p,const char*) { return p!=serum; });
    writeFile(dir/"user.ncs","other");
    install(accept);
    check(readFile(dir/"user.ncs")=="other","changed an existing mod");
    fs::remove(dir/"user.ncs");
    install([&](const fs::path& p,const char*) {
        if (p.filename()==target.filename()) writeFile(target,"concurrent install");
        return true;
    });
    check(readFile(target)=="concurrent install","replaced another install");
    install(accept);
    fs::remove(target);
    install(accept,true);
    check(readFile(target)==expected && readFile(serum)==std::string(113,'s'),"bad add-on or damaged serum");
    check(readFile(rim)==original,"modified source archive");
    install(accept);
    fs::remove_all(dir);
    std::error_code error;
    fs::create_directory(game/"elsewhere");
    fs::create_directory_symlink(game/"elsewhere",dir,error);
    if (!error) {
        install(accept);
        check(fs::is_empty(game/"elsewhere"),"followed symlink");
        fs::remove(dir);
    }
    install(accept,true);
    check(readFile(target)==expected,"wrong bytes in standalone install");
    install(accept);
    std::cout<<"Boarding fixture passed, including modified content, write conflicts and retry\n";
#ifdef K1_BOARDING_OPENSSL
    if (argc==2) {
        fs::remove_all(dir);
        for (auto name:stock)
            fs::copy_file(fs::path(argv[1])/name,game/name,fs::copy_options::overwrite_existing);
        const auto retail=readFile(rim);
        writeFile(rim,retail+"changed");
        install(digestMatches);
        writeFile(rim,retail);
        check(k1pc::repairSerumHook(game,log,digestMatches),"could not stage real serum alias");
        auto alias=readFile(serum);
        writeFile(serum,std::string(alias.size(),'x'));
        install(digestMatches);
        writeFile(serum,alias);
        install(digestMatches,true);
        auto script=retail.substr(695480,560);
        check(script.substr(270,4)=="\x3e\xcc\xcc\xcd","unexpected original delay");
        script.replace(270,4,4,'\0');
        check(readFile(target)==script && readFile(rim)==retail && readFile(serum)==alias,
              "timing fix changed unrelated bytes");
        install(digestMatches);
        std::cout<<"Private copy passed with retail digests and exact byte comparison\n";
    }
#else
    (void)argv;
    check(argc==1,"private testing needs K1_BOARDING_OPENSSL");
#endif
}
