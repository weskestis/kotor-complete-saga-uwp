// SPDX-License-Identifier: GPL-3.0-or-later
// Tiny synthetic ZIP entries exercise streaming import on Windows and Linux.
#include "install.hpp"
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <vector>
namespace {
namespace fs=std::filesystem;
void require(bool p,const char* desc){if(!p)throw std::runtime_error(desc);}
void word(std::string& s,std::uint32_t v,int width=2){
    while(width-->0){s.push_back(static_cast<char>(v&255));v>>=8;}
}
void archive(const fs::path& path,const std::string& extra,bool corrupt=false){
    std::vector<std::string> files={"dialog.tlk","chitin.key","data/models.bif","data/scripts.bif",
        "data/2da.bif","data/templates.bif","modules/end_m01aa.rim","modules/end_m01aa_s.rim",
        "modules/sta_m45ad_s.rim","TexturePacks/swpc_tex_gui.erf","TexturePacks/swpc_tex_tpa.erf",
        "data/sounds.bif","streammusic/al_en_rmmtarlrg.wav","streammusic/57.wav","movies/hspace.bik",
        "movies/01a.bik","swkotor.exe","saves/test.rim","miles/sound.dll",extra};
    std::string zip,directory;
    bool store=false;
    for(auto& item:files){
        auto name="game/"+item;
        auto at=static_cast<std::uint32_t>(zip.size());
        std::string h;
        word(h,20);word(h,0);word(h,store?0:8);word(h,0,4);
        word(h,corrupt&&item==extra?0:0xd3d99e8b,4); // CRC of 'A'
        word(h,store?1:3,4);word(h,1,4);word(h,static_cast<unsigned>(name.size()));word(h,0);
        word(zip,0x04034b50,4);zip+=h;zip+=name;
        if(store)zip+='A';else zip.append("\x73\x04\0",3);
        word(directory,0x02014b50,4);word(directory,20);directory+=h;
        directory.append(10,'\0');word(directory,at,4);directory+=name;
        store=!store;
    }
    auto at=static_cast<std::uint32_t>(zip.size());
    zip+=directory;
    word(zip,0x06054b50,4);word(zip,0,4);
    for(int i=0;i<2;++i)word(zip,static_cast<unsigned>(files.size()));
    word(zip,static_cast<unsigned>(directory.size()),4);word(zip,at,4);word(zip,0);
    std::ofstream f(path,std::ios::binary);f.write(zip.data(),static_cast<std::streamsize>(zip.size()));
    require(bool(f),"ZIP fixture");
}
}
void test_install(const std::filesystem::path& temp){
    auto state=temp/"LocalState";fs::create_directory(state);
    auto zip=state/"KOTOR1_PC.zip";
    auto dest=state/"KOTOR1_PC";
    auto fails=[&]{
        bool failed=false;
        try{k1::install_game(state);}catch(const std::runtime_error&){failed=true;}
        require(failed,"Bad install accepted");
    };
    archive(zip,"data/../../bad.bif");fails();
    require(!fs::exists(state/"bad.bif")&&!fs::exists(dest),"ZIP path validation");
    archive(zip,"Data/MODELS.bif");fails();
    require(!fs::exists(dest),"Case-insensitive duplicate");
    archive(zip,"dialog.tlk");fails();
    archive(zip,"movies/extra.bik",true);fails();
    require(fs::is_regular_file(dest/".k1-importing")&&!fs::exists(dest/"movies/extra.bik"),"Import interruption");
    archive(zip,"movies/extra.bik");
    int last=-1;
    auto path=k1::install_game(state,[&](int p,const std::string&){
        require(p>=last&&p<=100,"Installation progress");last=p;
    });
    require(path==dest&&last==100&&!fs::exists(dest/".k1-importing"),"Resume ZIP");
    require(!fs::exists(dest/"swkotor.exe")&&!fs::exists(dest/"saves")&&!fs::exists(dest/"miles"),"ZIP import scope");
    for(auto entry:{"movies/extra.bik","dialog.tlk","chitin.key","data/models.bif"})
        require(fs::file_size(dest/entry)==1&&std::ifstream(dest/entry,std::ios::binary).get()=='A',"ZIP member bytes");
    fs::remove(zip);
    require(k1::install_game(state)==dest,"Installed data must work without the archive");
}
