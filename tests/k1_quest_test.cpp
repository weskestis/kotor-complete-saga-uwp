// SPDX-License-Identifier: GPL-2.0-or-later
// g++ -std=c++17 tests/k1_quest_test.cpp -o test-boarding
// For a private installation add -DK1_QUEST_OPENSSL and -lcrypto,
// then pass its directory to the test binary. Only scratch copies are written.
#include "../pc/k1_boarding.hpp"
#include "../pc/k1_quests.hpp"
#include "../pc/k1_serum.hpp"
#include <functional>
#include <iostream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#ifdef K1_QUEST_OPENSSL
#include <openssl/sha.h>
#endif

namespace fs=std::filesystem;
static void check(bool condition,const char* message) {
    if (!condition) throw std::runtime_error(message);
}
struct Scratch {
    fs::path game=fs::temp_directory_path()/
        ("k1-quest-test-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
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
#ifdef K1_QUEST_OPENSSL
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
    using namespace k1pc::quest_detail;
    Scratch scratch;
    auto game=scratch.game, dir=game/"Override";
    fs::create_directory(game/"data");
    fs::create_directory(game/"modules");
    auto log=std::ostringstream{};
#ifdef K1_QUEST_OPENSSL
    if (argc==2) {
        fs::path source=argv[1];
        for (const auto& f:fs::directory_iterator(source/"modules"))
            fs::copy_file(f.path(),game/"modules"/f.path().filename());
        for (const auto& a:stock)
            if (!fs::exists(game/a.file)) fs::copy_file(source/a.file,game/a.file);
        check(k1pc::repairSerumHook(game,log,digestMatches),"serum");
        check(k1pc::repairBoardingCutscene(game,log,digestMatches),"boarding");
        check(k1pc::repairQuestChecks(game,log,digestMatches),"quest setup");
        for (const auto& c:changes) check(digestMatches(dir/c.file,c.result),"bad installed digest");
        for (const auto& a:stock) check(digestMatches(game/a.file,a.hash),"stock archive changed");
        check(!k1pc::repairQuestChecks(game,log,digestMatches),"unnecessary reinstall");
        for (const auto& c:changes) {
            fs::remove(dir/c.file);
            check(k1pc::repairQuestChecks(game,log,digestMatches),"partial install retry");
            check(digestMatches(dir/c.file,c.result),"bad retry digest");
        }
        for (const auto& file:existing) {
            fs::remove(dir/file.file);
            k1pc::repairSerumHook(game,log,digestMatches);
            k1pc::repairBoardingCutscene(game,log,digestMatches);
            check(digestMatches(dir/file.file,file.hash),"old override not recovered");
            check(!k1pc::repairQuestChecks(game,log,digestMatches),"unexpected quest repair");
        }
        fs::remove(dir/existing[0].file);
        fs::remove(dir/existing[1].file);
        const auto dlg=dir/changes[5].file;
        auto original=readFile(dlg);
        writeFile(dlg,"test mod");
        check(!k1pc::repairSerumHook(game,log,digestMatches),"modified dialogue accepted by serum repair");
        check(!k1pc::repairBoardingCutscene(game,log,digestMatches),"modified dialogue accepted by boarding repair");
        check(!k1pc::repairQuestChecks(game,log,digestMatches),"modified dialogue accepted by quest repair");
        check(!fs::exists(dir/existing[0].file) && !fs::exists(dir/existing[1].file) &&
              readFile(dlg)=="test mod","user changes disturbed");
        writeFile(dlg,original);
        check(k1pc::repairSerumHook(game,log,digestMatches),"recognized serum retry");
        check(k1pc::repairBoardingCutscene(game,log,digestMatches),"recognized guard retry");
        for (const auto& c:changes) check(digestMatches(dir/c.file,c.result),"unexpected quest overwrite");
        std::cout<<log.str()<<"Original inputs and installed scripts verified\n";
        return 0;
    }
#endif
    (void)argc; (void)argv;
    fs::create_directory(dir);
    for (const auto& a:stock) writeFile(game/a.file,"base");
    for (const auto& a:existing) writeFile(dir/a.file,a.hash);
    const auto baseCount=std::distance(fs::directory_iterator(game/"modules"),fs::directory_iterator{});
    check(baseCount<=234 && baseCount%2==0,"invalid module count");
    for (int i=0;i<(234-baseCount)/2;++i) {
        auto name="synthetic"+std::to_string(i);
        writeFile(game/"modules"/(name+".rim"),"");
        writeFile(game/"modules"/(name+"_s.rim"),"");
    }
    for (size_t i=0;i<std::size(changes);++i) {
        const auto& c=changes[i];
        std::string code(c.bytes,'\0');
        if (i<4) {
            code.replace(45,5,"\x05\x00\x02\x42\x01",5);
            code[56]=11;
            if (i==0) code[55]=6;
        } else if (i==5) {
            code.replace(43376,24,"Quest fixture 0000000099");
        } else if (i>=6 && i<=12) {
            const bool set=i==6 || (i>=9 && i<=11);
            code[12]=static_cast<char>(code.size());
            if (i==11) code[26]=2;
            const std::string key=i<9 ? "Dan_Deesra_Hunt" : "Tar_VulkSpice";
            code.replace((set?27:25)+4,key.size(),key);
            if (i==8 || i==12) { code[47+(i==8?7:5)]=1; code[48+(i==8?7:5)]=11; }
        } else if (i==13) {
            code.replace(101,6,"\x04\x04\x3f\x80\0\0",6);
        } else if (i==14) {
            code.replace(60,15,"kas23_swordhilt");
        } else if (i==15) {
            code[12]=static_cast<char>(code.size());
            code[47]=16;
            code.replace(48,16,"kas25_swordblade");
        } else if (i==16 || i==17) {
            code.replace(0,8,"UTI V3.2");
        } else if (i==18) {
            code[468]=1; code[499]=16;
            code.replace(444,5,"\x05\0\x02\x64\0",5);
            code.replace(910,5,"\x05\0\x02\x34\x01",5);
            code.replace(625,2,"\x2c\x10",2);
            code.replace(657,9,"Invisible");
            code[791]='F'; code[826]='D'; code[831]='S'; code[871]='W'; code[934]='T';
        } else {
            code.replace(71,13,"tar_janicesmb");
            code[12]=static_cast<char>(155);
            code[66]=38;
            code[70]=13;
        }
        std::fstream out(game/c.archive,std::ios::binary|std::ios::in|std::ios::out);
        out.seekp(c.offset).write(code.data(),static_cast<std::streamsize>(code.size()));
        check(bool(out),"synthetic script");
    }
    auto match=[&](const fs::path& path,const char* hash) {
        if (path.filename()=="scripts.bif") return fs::file_size(path)>2065000;
        if (path.extension()!=".ncs" && path.extension()!=".dlg" && path.extension()!=".uti") return fs::file_size(path)>0;
        auto data=readFile(path);
        for (size_t i=0;i<std::size(changes);++i) {
            auto& c=changes[i];
            if (path.filename()!=c.file) continue;
            if (std::string(hash)!=c.result) return false;
            if (i==5) {
                if (data.size()!=258569) return false;
                for (size_t pos : {34556,44756,54404,63224})
                    if (data.substr(pos,12)!=data.substr(43376,12) ||
                        data.substr(pos+24,12)!=data.substr(43388,12)) return false;
                return true;
            }
            if (i>=6 && i<=12) {
                const bool set=i==6 || (i>=9 && i<=11);
                const size_t p=set ? 27 : 25;
                return data.size()+size_t(i<9 ? 7 : 5)==c.bytes &&
                       static_cast<unsigned char>(data[12])==data.size() &&
                       data[p+5]==9 && data[p+7]==6 && data[p+12]==5 &&
                       static_cast<unsigned char>(data[p+15])==(set ? 0xa8 : 0xa7) &&
                       data[p+16]==(set ? 3 : 2) && (i!=11 || data[26]==0) &&
                       ((i!=8 && i!=12) || (data[47]==0 && data[48]==14));
            }
            if (i==14) return data.size()==94 && data.substr(60,15)=="kas25_swordhilt";
            if (i==15) return data.size()==172 && static_cast<unsigned char>(data[12])==172 &&
                data[47]==15 && data.substr(48,15)=="kas25_swordhilt";
            if (i==16 || i==17) return data.size()==changes[i].bytes && data.substr(0,8)=="UTI V3.2";
            if (i==18) return data.size()==1041 && data[468]==0 && data[499]==15 &&
                data.compare(9,4,"\0\0\x04\x11",4)==0 &&
                data.compare(54,4,"\0\0\x03\xce",4)==0 && data.compare(79,4,"\0\0\x03\xb7",4)==0 &&
                data.compare(407,4,"\0\0\x02\x67",4)==0 &&
                data.compare(625,10,data,641,10)==0 && data.compare(635,6,"\x1d\0\0\0\x01\x5e",6)==0 &&
                data[807]=='F' && data[842]=='D' && data[847]=='S' && data[887]=='W' && data[950]=='T' &&
                data.compare(926,5,"\x05\0\x02\x34\x01",5)==0 && data.compare(983,2,"\x20\0",2)==0 &&
                data.substr(995,9)=="Invisible" && data.compare(1009,5,"\x05\0\0\x06\x02",5)==0 &&
                data.compare(1028,13,"\x05\0\x02\x64\0\x25\0\xff\xff\xfd\x92\x20\0",13)==0;
            if (i==13) return data.size()==168 && data.compare(101,6,"\x1d\0\0\0\0\x19",6)==0;
            if (i==4) return data.size()==154 && data.substr(71,12)=="tar_janicemb" &&
                static_cast<unsigned char>(data[12])==154 && data[66]==37 && data[70]==12;
            return data.size()==114 && data[48]==68 &&
                (i==0 ? data[55]==3 && data[56]==13 : data[56]==11);
        }
        return data==hash;
    };
    auto run=[&](){return k1pc::repairQuestChecks(game,log,match);};
    writeFile(dir/"MyMod.ncs","custom");
    check(!run() && !fs::exists(dir/changes[0].file),"mixed override");
    fs::remove(dir/"MyMod.ncs");
    writeFile(game/"modules"/"area.MOD","mod");
    check(!run(),"modified module");
    fs::remove(game/"modules"/"area.MOD");
    writeFile(game/"chitin.key","");
    check(!run(),"modified archive");
    writeFile(game/"chitin.key","model");
    bool blocked=false;
    auto conflict=[&](const fs::path& path,const char* hash) {
        if (path.filename()==changes[1].file && !blocked) {
            blocked=true;
            writeFile(dir/changes[1].file,"custom");
        }
        return match(path,hash);
    };
    check(!k1pc::repairQuestChecks(game,log,conflict) && blocked,"write conflict");
    check(readFile(dir/changes[1].file)=="custom" && !fs::exists(dir/changes[0].file),"changed foreign script");
    fs::remove(dir/changes[1].file);
    check(run() && !run(),"installation and recheck");
    fs::remove(dir/changes[3].file);
    check(run() && !run(),"recover interrupted install");
    for (const auto& f:fs::directory_iterator(game))
        check(f.path().filename().string().find(".k1-dialogue-")==std::string::npos,"staging residue");
    std::cout<<"Dialogue checks passed including content mismatch, collision, retry and recheck\n";
}
