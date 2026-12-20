// SPDX-License-Identifier: GPL-2.0-or-later
#include "launch.hpp"
#include <iostream>
#include <iterator>

template<class Fn>
bool rejected(Fn action, const std::string& expected) {
    try { action(); }
    catch(const std::runtime_error& e) {
        return std::string(e.what()).find(expected)!=std::string::npos;
    }
    return false;
}
std::string contents(const std::filesystem::path& file) {
    std::ifstream in(file,std::ios::binary);
    if(!in)throw std::runtime_error("Cannot read "+file.string());
    return {std::istreambuf_iterator<char>(in),{}};
}

void makeGame(const std::filesystem::path& expected) {
    namespace fs=std::filesystem;
    for(const auto* file:{"swkotor.exe","chitin.key","dialog.tlk","Mss32.dll","binkw32.dll",
        "data/scripts.bif","data/2da.bif","data/templates.bif","modules/end_m01aa.rim",
        "modules/end_m01aa_s.rim","modules/sta_m45ad_s.rim"}) {
        fs::create_directories((expected/file).parent_path());
        std::ofstream(expected/file)<<"dummy";
    }
    auto sized=[&](const char* name, std::uintmax_t size) {
        fs::create_directories((expected/name).parent_path());
        std::ofstream f(expected/name,std::ios::binary);
        f.seekp(static_cast<std::streamoff>(size-1)); f.put(0);
    };
    sized("data/sounds.bif",194679056);
    sized("data/models.bif",954052730);
    sized("TexturePacks/swpc_tex_tpa.erf",399642722);
    sized("TexturePacks/swpc_tex_gui.erf",111598685);
    sized("streammusic/al_en_rmmtarlrg.wav",9781224);
    sized("streammusic/57.wav",7516116);
    sized("movies/hspace.bik",43366768);
    sized("movies/01a.bik",42101388);
}

int main(int argc, char** argv) {
    if(argc!=2)return 2;
    namespace fs=std::filesystem;
    auto root=fs::absolute(argv[1]);
    if(!fs::create_directory(root))return 2; // Refuse any existing folder.
    auto locate=[&]{return k1pc::locate(root);};
    if(!rejected(locate,"Game data not found"))return 1;
    auto expected=root/"KOTOR1"/"KOTOR1_PC";
    makeGame(expected);
    auto game=locate();
    if(game!=expected)return 1;
    auto bin=root/"test-app";
    fs::create_directories(bin);
    auto start=[&]{return k1pc::launch(root,bin,locate());};
    if(!rejected(start,"Wine.zip") || fs::exists(game/"swkotor.ini"))return 1;
    std::ofstream(bin/"Wine.zip")<<"test";
    auto a=start();
    if(a.back()!="/mnt/drive_k/swkotor.exe" || !fs::is_directory(game/"saves") ||
       !fs::is_directory(root/"K1Runtime") || !k1pc::plain(game/"swkotor.ini"))return 1;
    const auto ini=game/"swkotor.ini";
    const auto temp=game/"swkotor.ini.k1tmp";
    const auto defaults=contents(ini);
    if(defaults.find("AutoSave=1\r\n")==std::string::npos || fs::exists(temp))return 1;
    const auto save=game/"saves"/"000000 - QUICKSAVE"/"SAVEGAME.sav";
    fs::create_directory(save.parent_path());
    std::ofstream(save,std::ios::binary)<<"test-save";
    std::ofstream(ini,std::ios::app)<<"custom";
    if(start()!=a || contents(ini)!=defaults+"custom" || contents(save)!="test-save")return 1;

    // Simulate interruption before the first successful settings write.
    fs::resize_file(ini,0);
    std::ofstream(temp)<<"partial";
    if(start()!=a || contents(ini)!=defaults || fs::exists(temp) || contents(save)!="test-save")return 1;
    fs::remove(ini);
    fs::create_directory(temp);
    if(!rejected(start,"swkotor.ini.k1tmp") || fs::exists(ini))return 1;
    fs::remove(temp);
#ifndef _WIN32
    fs::create_symlink(root/"outside",ini);
    if(!rejected(start,"swkotor.ini") || fs::exists(root/"outside"))return 1;
    fs::remove(ini);
    fs::rename(game/"saves",game/"keep");
    fs::create_directory_symlink(game/"keep",game/"saves");
    if(!rejected(start,"saves") || fs::exists(ini))return 1;
    fs::remove(game/"saves");
    fs::rename(game/"keep",game/"saves");
#endif
    std::ofstream(game/".k1-importing")<<"K1PACK01\n";
    if(!rejected(start,"incomplete"))return 1;
    fs::remove(game/".k1-importing");
    if(start()!=a || contents(save)!="test-save")return 1;
    for(const auto& part:k1pc::gameParts) {
        const auto file=game/part.path;
        fs::rename(file,game/"temporary");
        if(!rejected(locate,part.path))return 1;
        fs::rename(game/"temporary",file);
        fs::resize_file(file,part.size-1);
        if(!rejected(locate,part.path))return 1;
        fs::resize_file(file,part.size);
    }
    if(start()!=a || contents(save)!="test-save")return 1;
    // A complete-looking copy at the root must not hide an approved
    // wrapped installation, even when the wrapper is that same root.
    const auto first=root/"KOTOR1";
    makeGame(first);
    auto approved=[](const fs::path& dir) {
        for(const auto* file:{"swkotor.exe","Mss32.dll","binkw32.dll"})
            if(contents(dir/file)!="dummy")return false;
        return true;
    };
    auto selectGame=[&]{return k1pc::locate(root,approved);};
    if(selectGame()!=first)return 1;
    for(const auto* file:{"swkotor.exe","Mss32.dll","binkw32.dll"}) {
        std::ofstream(first/file)<<"other";
        if(locate()!=first || selectGame()!=game || k1pc::launch(root,bin,selectGame())!=a ||
           contents(first/file)!="other" || fs::exists(first/"swkotor.ini") ||
           fs::exists(first/"saves") || contents(save)!="test-save")return 1;
        std::ofstream(first/file)<<"dummy";
    }
    std::ofstream(first/"swkotor.exe")<<"other";
    std::ofstream(game/"Mss32.dll")<<"other";
    if(!rejected(selectGame,"Check that swkotor.exe, Mss32.dll and binkw32.dll match your original GOG 1.03 copy.") ||
       contents(first/"swkotor.exe")!="other" || contents(game/"Mss32.dll")!="other" ||
       contents(save)!="test-save" || contents(ini)!=defaults)return 1;
    std::cout<<"Launch, resume, all 8 missing/truncated parts, alternate installs, save and settings preservation passed.\n";
}
