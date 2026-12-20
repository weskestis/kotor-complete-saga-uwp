// SPDX-License-Identifier: GPL-2.0-or-later
// g++ -std=c++17 tests/serum_test.cpp -o test-serum
// To also run against a private installation, build with -DK1_SERUM_OPENSSL
// and -lcrypto, then pass the game directory to the test binary.
#include "../pc/k1_serum.hpp"
#include <iostream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#ifdef K1_SERUM_OPENSSL
#include <openssl/sha.h>
#endif

namespace fs=std::filesystem;
static void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
struct Scratch {
    fs::path game=fs::temp_directory_path()/
        ("k1-serum-test-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Scratch() { check(fs::create_directory(game),"temporary directory already exists"); }
    ~Scratch() { std::error_code ec; fs::remove_all(game,ec); }
};
static std::string read(const fs::path& path) {
    std::ifstream in(path,std::ios::binary);
    check(bool(in),"cannot read test file");
    return std::string(std::istreambuf_iterator<char>(in),{});
}
static void write(const fs::path& p, const std::string& s) {
    std::ofstream out(p,std::ios::binary);
    out<<s;
    out.close();
    check(bool(out),"cannot create fixture");
}
#ifdef K1_SERUM_OPENSSL
static bool shaMatches(const fs::path& file,const char* hex) {
    const auto data=read(file);
    unsigned char digest[SHA256_DIGEST_LENGTH]{};
    if (!SHA256(reinterpret_cast<const unsigned char*>(data.data()),data.size(),digest)) return false;
    constexpr const char* digits="0123456789abcdef";
    for (unsigned char b : digest) {
        if (*hex++!=digits[b>>4] || *hex++!=digits[b&15]) return false;
    }
    return *hex==0;
}
#endif
int main(int argc,char** argv) {
    Scratch scratch;
    const auto game=scratch.game, alias=game/"Override"/"hasserum.ncs";
    const auto rim=game/"modules"/"tar_m04aa_s.rim";
    const char* files[]={"swkotor.exe","dialog.tlk","chitin.key","patch.erf",
                        "modules/tar_m04aa.rim","modules/tar_m04aa_s.rim"};
    fs::create_directory(game/"modules");
    const std::string mock(113,'x');
    for (auto f : files) write(game/f,"fixture");
    write(rim,std::string(236424,'-')+mock);
    std::ostringstream log;
    auto test=[&](auto match, bool expected=false) {
        log.str("");
        check(k1pc::repairSerumHook(game,log,match)==expected,"unexpected installation result");
        check(!log.str().empty(),"missing log");
        for (const auto& file : fs::directory_iterator(game))
            check(file.path().filename().string().find(".k1-serum-")!=0,"unfinished temporary file");
    };
    auto accept=[](const auto&,const char*){return true;};
    write(rim,"short");
    test(accept);
    write(rim,std::string(236424,'-')+mock);
    test([](const fs::path& p,const char*){return p.filename()!="dialog.tlk";});
    test([](const fs::path& p,const char*){return p.filename()!="hasserum.ncs";});
    test([](const fs::path& p,const char*){
        if (p.filename()=="hasserum.ncs") throw std::runtime_error("simulated read failure");
        return true;
    });
    check(!fs::exists(alias.parent_path()),"failed verification published an override");
    write(game/"modules"/"TAR_M04AA.MOD","mod");
    test(accept);
    fs::remove(game/"modules"/"TAR_M04AA.MOD");
    fs::create_directory(game/"override");
    write(game/"override"/"other.file","mod");
    test(accept);
    check(read(game/"override"/"other.file")=="mod","modified existing override");
    fs::remove_all(game/"override");
    write(game/"Override","existing file");
    test(accept);
    check(read(game/"Override")=="existing file","replaced non-directory Override");
    fs::remove(game/"Override");
    test([&](const fs::path& p,const char*) {
        if (p.filename()=="hasserum.ncs") {
            fs::create_directory(game/"Override");
            write(alias,"another installer");
        }
        return true;
    });
    check(read(alias)=="another installer","overwritten concurrent installation");
    test(accept);
    check(read(alias)=="another installer","overwritten existing installation");
    fs::remove_all(game/"Override");
    test(accept,true);
    check(read(alias)==mock,"wrong condition bytes");
    test(accept);
    const auto dir=alias.parent_path();
    fs::remove(alias);
    test(accept); // Never adopt an empty directory.
    const auto& quest=k1pc::quest_detail::changes[0];
    const auto& guard=k1pc::quest_detail::existing[1];
    const auto script=dir/quest.file, boarding=dir/guard.file;
    auto verified=[&](const fs::path& path,const char* hash) {
        if (path==script) return std::string(hash)==quest.result && read(path)=="verified quest";
        if (path==boarding) return std::string(hash)==guard.hash && read(path)=="verified guard";
        return true;
    };
    auto mixedCase=std::string(quest.file);
    mixedCase[0]='K';
    write(dir/mixedCase,"verified quest");
    test(accept);
    fs::remove(dir/mixedCase);
    std::error_code ec;
    fs::create_symlink(rim,script,ec);
    if (!ec) {
        test(accept);
        check(fs::is_symlink(script),"changed linked script");
        fs::remove(script);
    }
    write(script,"edited quest");
    test(verified);
    write(script,"verified quest");
    write(boarding,"edited guard");
    test(verified);
    write(boarding,"verified guard");
    write(dir/"user.ncs","other");
    test(verified);
    fs::remove(dir/"user.ncs");
    write(game/"custom.MOD","other");
    test(verified);
    fs::remove(game/"custom.MOD");
    test([&](const fs::path& path,const char* hash) {
        if (path.filename()==alias.filename()) write(script,"concurrent mod");
        return verified(path,hash);
    });
    check(!fs::exists(alias) && read(script)=="concurrent mod","published beside changed content");
    write(script,"verified quest");
    const auto stamp=fs::last_write_time(boarding);
    test(verified,true);
    check(read(alias)==mock && read(boarding)=="verified guard" &&
          fs::last_write_time(boarding)==stamp && read(script)=="verified quest",
          "failed to restore only the missing condition");
    fs::remove(alias);
    fs::remove(boarding);
    test(verified,true); // Only a verified quest file remains.
    check(read(alias)==mock,"failed to restore with only a quest file");
    std::cout<<"Serum fixture passed, including hash rejection, write conflict and retry\n";
#ifdef K1_SERUM_OPENSSL
    if (argc==2) {
        fs::remove_all(game/"Override");
        for (auto f : files)
            fs::copy_file(fs::path(argv[1])/f,game/f,fs::copy_options::overwrite_existing);
        const auto original=read(rim);
        write(rim,original+"changed");
        test(shaMatches);
        check(!fs::exists(alias),"modified module accepted");
        write(rim,original);
        test(shaMatches,true);
        check(read(alias)==original.substr(236424,113),"alias differs from the stock script");
        check(read(rim)==original,"stock data changed");
        test(shaMatches);
        std::cout<<"Private GOG copy passed with actual file digests and byte comparison\n";
    }
#else
    (void)argv;
    check(argc==1,"recompile with K1_SERUM_OPENSSL for private copy tests");
#endif
}
