// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace k1pc {
namespace fs=std::filesystem;
inline bool plain(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(fs::symlink_status(p,ec)) && fs::file_size(p,ec)>0 && !ec;
}
inline bool isFolder(const fs::path& p) {
    std::error_code ec;
    return fs::is_directory(fs::symlink_status(p,ec));
}
inline fs::path locate(const fs::path& state) {
    // Device Portal may expand the upload into an additional wrapper folder.
    std::vector<std::pair<fs::path,unsigned>> candidates;
    for(const auto* name:{"KOTOR1","KOTOR1_PC","game"})
        if(isFolder(state/name))candidates.emplace_back(state/name,0);

    std::string missing;
    for(std::size_t i=0;i<candidates.size();++i) {
        auto [p,depth]=candidates[i];
        if(plain(p/"swkotor.exe")) {
            bool ok=true;
            for(const auto* f:{"chitin.key","dialog.tlk","Mss32.dll","binkw32.dll",
                 "data/models.bif","data/scripts.bif","data/2da.bif","data/templates.bif",
                 "modules/end_m01aa.rim","modules/end_m01aa_s.rim","modules/sta_m45ad_s.rim",
                 "TexturePacks/swpc_tex_gui.erf"}) {
                if(!plain(p/f)) {
                    if(missing.empty())missing=f;
                    ok=false;
                    break;
                }
            }
            if(ok)return p;
        }
        if(depth>=3)continue;
        for(const auto* child:{"KOTOR1","KOTOR1_PC","game","app","swkotor",
                                "Star Wars - Knights of the Old Republic"})
            if(isFolder(p/child))candidates.emplace_back(p/child,depth+1);
    }
    if(!missing.empty())throw std::runtime_error("The PC copy is incomplete. Missing "+missing+".");
    throw std::runtime_error("Place the full PC installation including swkotor.exe in LocalState/KOTOR1. The CP1G prologue cannot run the PC game.");
}
inline void installSettings(const fs::path& game) {
    const auto file=game/"swkotor.ini";
    if(plain(file))return;
    if(fs::exists(file))throw std::runtime_error("Check swkotor.ini in the PC game folder.");
    std::ofstream cfg(file,std::ios::binary);
    cfg<<"[Display Options]\r\nFullScreen=1\r\nAllowWindowedMode=1\r\nWidth=1024\r\nHeight=768\r\n"
         "BitsPerPixels=32\r\nRefreshRate=60\r\nDisable Movies=0\r\nDisable Intro Movies=1\r\n\r\n"
         "[Graphics Options]\r\nFullScreen=1\r\nWidth=1024\r\nHeight=768\r\nRefreshRate=60\r\n"
         "Texture Quality=2\r\nV-Sync=1\r\nEnableHardwareMouse=0\r\nAnti Aliasing=0\r\nAnisotropy=0\r\n"
         "Frame Buffer=0\r\nSoft Shadows=0\r\nShadows=1\r\nGrass=1\r\n\r\n"
         "[Sound Options]\r\nDisable Sound=0\r\nSound Init=1\r\n\r\n"
         "[Game Options]\r\nAutoSave=1\r\nSubtitles=1\r\n";
    cfg.close();
    if(!cfg)throw std::runtime_error("Could not save the initial PC graphics settings.");
}
inline std::vector<std::string> launch(const fs::path& state,const fs::path& installed,
                                       const fs::path& game) {
    auto profile=state/"K1Runtime";
    fs::create_directories(profile);
    fs::create_directories(game/"saves");
    installSettings(game);
    if(!plain(installed/"Wine.zip"))throw std::runtime_error("Wine.zip missing from package.");
    return {(installed/"uwp.exe").string(),"-root",profile.string(),"-zip",
        (installed/"Wine.zip").string(),"-mount_drive",game.string(),"k","-w","/mnt/drive_k",
        "-resolution","1024x768","-log",(state/"K1-session.log").string(),
        "/bin/wine","/mnt/drive_k/swkotor.exe"};
}
}
