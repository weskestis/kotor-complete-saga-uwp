// SPDX-License-Identifier: GPL-2.0-or-later
// g++ -std=c++17 tests/boarding_test.cpp -o test-boarding
// For a private installation add -DK1_BOARDING_OPENSSL and -lcrypto,
// then pass its directory to the test binary. Only scratch copies are written.
#include "../pc/k1_boarding.hpp"
#include "../pc/k1_serum.hpp"
#include <functional>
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
static void verifyGuard(const std::string& first,std::string original,
                        const std::string& code,bool second) {
    const auto start=original.size()-8;
    check(code.size()==original.size()+109,"incorrect guard length");
    auto byte=[&](std::size_t pos){return static_cast<unsigned char>(code.at(pos));};
    auto word=[&](std::size_t pos) {
        std::uint32_t value=0;
        for (int i=0;i<4;++i) value=value*256+byte(pos+i);
        return value;
    };
    check(word(9)==code.size(),"bad NCS size");
    if (second) {
        check(original.substr(270,4)=="\x3e\xcc\xcc\xcd","unexpected original delay");
        original.replace(270,4,4,'\0');
    }
    auto withoutGuard=code;
    withoutGuard.erase(start,109);
    withoutGuard.replace(9,4,original.substr(9,4));
    check(withoutGuard==original,"unrelated instructions changed");
    check(code.substr(start,10)==first.substr(212,10) && code.substr(start+54,6)==first.substr(228,6)
          && code.substr(start+68,30)==first.substr(242,30),"wrong effect or stored stack");
    auto branch=[&](unsigned pos,unsigned opcode,unsigned dest) {
        check(byte(start+pos)==opcode && byte(start+pos+1)==0 && pos+word(start+pos+2)==dest,
              "branch does not land at the expected instruction");
    };
    auto action=[&](unsigned pos,unsigned id,unsigned count) {
        check(byte(start+pos)==5 && word(start+pos+1)==(id<<8)+count,"wrong guard action");
    };
    auto actor=[&](unsigned pos,unsigned pushed) {
        check(code.substr(start+pos,2)=="\x03\x01" &&
              word(start+pos+2)==0u-(second?16:4)-pushed &&
              byte(start+pos+6)==0 && byte(start+pos+7)==4,"wrong delayed actor");
    };
    branch(10,29,98); // Skip the stored action and queue it for three seconds later.
    actor(16,0); action(24,42,1); branch(29,31,96); // Missing actor returns.
    actor(35,0); action(43,140,1); branch(48,37,96); // Already dead returns.
    actor(60,4);
    check(code.substr(start+98,2)=="\x04\x04" && word(start+100)==0x40400000,"wrong timeout");
    action(104,7,2);
}
int main(int argc,char** argv) {
    Scratch scratch;
    const auto game=scratch.game, modules=game/"modules", dir=game/"Override";
    const auto rim=modules/"end_m01aa_s.rim", serum=dir/"hasserum.ncs";
    const auto first=dir/"k_pend_cut2_1.ncs", second=dir/"k_pend_cut2_2.ncs";
    const char* stock[]={"swkotor.exe","dialog.tlk","chitin.key","patch.erf",
        "modules/end_m01aa.rim","modules/end_m01aa_s.rim","modules/tar_m04aa.rim","modules/tar_m04aa_s.rim"};
    fs::create_directory(modules);
    for (auto name:stock) writeFile(game/name,"fixture");
    // Synthetic placeholders at the two offsets. No retail script required.
    auto script=[](unsigned size,char fill) {
        std::string code(size,fill);
        code.replace(0,11,"NCS V1.0B\0\0",11);
        code[11]=static_cast<char>(size>>8);
        code[12]=static_cast<char>(size&255);
        code.replace(size-8,8,"\x1b\0\xff\xff\xff\xf0\x20\0",8);
        return code;
    };
    auto a=script(492,'a'), b=script(560,'b');
    a.replace(212,10,10,'s');
    a.replace(228,6,6,'t');
    a.replace(242,30,30,'e');
    b.replace(268,11,"\x04\x04\x3e\xcc\xcc\xcd\x05\0\0\x07\x02",11);
    b.replace(359,11,"\x04\x04\x3d\xcc\xcc\xcd\x05\0\0\x07\x02",11);
    const auto original=std::string(694972,'-')+a+std::string(16,'-')+b;
    std::ostringstream log;
    auto install=[&](std::function<bool(const fs::path&,const char*)> matches,bool success=false) {
        log.str("");
        check(k1pc::repairBoardingCutscene(game,log,matches)==success,"unexpected installation result");
        check(!log.str().empty(),"no status reported");
        for (const auto& entry:fs::directory_iterator(game))
            check(entry.path().filename().string().find(".k1-boarding-")!=0,"leaked staging file");
    };
    auto accept=[](const fs::path&,const char*) { return true; };
    install(accept); // short RIM
    for (auto offset:{694972+12,694972+484,695480+272,695480+362,695480+552}) {
        auto bad=original;
        bad[offset]='X';
        writeFile(rim,bad);
        install(accept);
    }
    writeFile(rim,original);
    for (auto name:stock)
        install([&](const fs::path& p,const char*) { return p!=game/name; });
    for (auto reject:{
        "1613c4f39a4e2a62c8274376091c6714c99b1c8549b68ba97b63934881e96944",
        "6e5360f8c08b60940bb95bf43200621dce3f04cc8946213b4b5a425a589e86c1",
        "c452f5501d59fee2f4e852a17d4ce6c5f1d3a09b65da52910450c95f58ef05aa",
        "315f3ddffae6129ec132e7b34bb7325f9102f065d009eae3cfbb410dfa53b3f7"})
        install([&](const fs::path&,const char* hash) { return std::string(hash)!=reject; });
    install([&](const fs::path& p,const char*) {
        if (p.filename()==second.filename()) throw std::runtime_error("hash error");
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
        if (p.filename()==second.filename() && !fs::exists(second)) writeFile(second,"concurrent install");
        return true;
    });
    check(!fs::exists(first) && readFile(second)=="concurrent install","replaced another install");
    install(accept);
    fs::remove(second);
    // Interrupt after the first publication, then retry with the same verified file.
    install([&](const fs::path& p,const char*) {
        if (p==first) throw std::runtime_error("interrupted after guard one");
        return true;
    });
    const auto saved=readFile(first);
    check(!fs::exists(second),"partial install not exercised");
    verifyGuard(a,a,saved,false);
    install([&](const fs::path& p,const char*) {return p!=first;});
    check(!fs::exists(second) && readFile(first)==saved,"adopted an unknown first script");
    auto stamp=fs::last_write_time(first);
    install(accept,true);
    check(fs::last_write_time(first)==stamp && readFile(first)==saved,"retry replaced existing guard");
    verifyGuard(a,b,readFile(second),true);
    check(readFile(serum)==std::string(113,'s') && readFile(rim)==original,"damaged serum or RIM");
    install(accept);
    fs::remove(first);
    writeFile(first,"partial user mod");
    install(accept);
    check(readFile(first)=="partial user mod","overwrote incomplete mod");
    fs::remove(first);
    install(accept,true);
    check(readFile(first)==saved,"could not restore missing first guard");
    // A verified quest-only directory also belongs to the app. A filename
    // on its own is insufficient, including when only one guard is missing.
    fs::remove(serum);
    fs::remove(first);
    fs::remove(second);
    const auto& quest=k1pc::quest_detail::changes[0];
    const auto file=dir/quest.file;
    auto verified=[&](const fs::path& p,const char* hash) {
        return p!=file || (std::string(hash)==quest.result && readFile(p)=="verified");
    };
    writeFile(file,"modified");
    install(verified);
    check(!fs::exists(first) && !fs::exists(second) && readFile(file)=="modified",
          "adopted modified quest file");
    writeFile(file,"verified");
    stamp=fs::last_write_time(file);
    install(verified,true);
    check(readFile(first)==saved && readFile(file)=="verified" && fs::last_write_time(file)==stamp,
          "failed to restore guards alongside a quest file");
    verifyGuard(a,b,readFile(second),true);
    fs::remove(second);
    writeFile(file,"modified");
    install(verified);
    check(!fs::exists(second) && readFile(first)==saved,"ignored modified quest on retry");
    writeFile(file,"verified");
    install(verified,true);
    verifyGuard(a,b,readFile(second),true);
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
    verifyGuard(a,a,readFile(first),false);
    verifyGuard(a,b,readFile(second),true);
    check(!fs::exists(serum),"added unexpected serum alias");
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
        const auto one=retail.substr(694972,492);
        verifyGuard(one,one,readFile(first),false);
        verifyGuard(one,retail.substr(695480,560),readFile(second),true);
        check(readFile(rim)==retail && readFile(serum)==alias,"damaged archive or Taris alias");
        install(digestMatches);
        const auto firstBytes=readFile(first), secondBytes=readFile(second);
        fs::remove(second);
        writeFile(first,std::string(firstBytes.size(),'x'));
        install(digestMatches);
        check(!fs::exists(second),"accepted modified guard");
        writeFile(first,firstBytes);
        install(digestMatches,true);
        check(readFile(first)==firstBytes && readFile(second)==secondBytes,"retail retry failed");
        std::cout<<"Private copy passed with retail digests and exact byte comparison\n";
    }
#else
    (void)argv;
    check(argc==1,"private testing needs K1_BOARDING_OPENSSL");
#endif
}
