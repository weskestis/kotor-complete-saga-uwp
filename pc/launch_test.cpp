// SPDX-License-Identifier: GPL-2.0-or-later
#include "launch.hpp"
#include <iostream>
int main(int argc, char** argv) {
    if(argc!=2)return 2;
    namespace fs=std::filesystem;
    auto root=fs::absolute(argv[1]);
    if(!fs::create_directory(root))return 2; // Refuse any existing folder.
    auto expected=root/"KOTOR1"/"KOTOR1_PC";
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
    auto game=k1pc::locate(root);
    if(game!=expected)return 1;
    auto bin=root/"test-app";
    fs::create_directories(bin);
    std::ofstream(bin/"Wine.zip")<<"test";
    auto a=k1pc::launch(root,bin,game);
    if(a.back()!="/mnt/drive_k/swkotor.exe" || !fs::is_directory(game/"saves") ||
       !fs::is_directory(root/"K1Runtime") || !k1pc::plain(game/"swkotor.ini"))return 1;
    const auto settings=fs::file_size(game/"swkotor.ini");
    std::ofstream(game/"swkotor.ini",std::ios::app)<<"custom";
    k1pc::installSettings(game);
    if(fs::file_size(game/"swkotor.ini")!=settings+6)return 1;
    for(const auto *file:{"data/models.bif","streammusic/57.wav","movies/01a.bik"}) {
        fs::rename(game/file,game/"temporary");
        bool rejected=false;
        try {k1pc::locate(root);} catch(const std::runtime_error&) {rejected=true;}
        fs::rename(game/"temporary",game/file);
        if(!rejected)return 1;
    }
    std::cout<<"Launch, missing parts, save folder and config preservation passed.\n";
}
