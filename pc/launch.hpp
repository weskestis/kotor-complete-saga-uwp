// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <cstdint>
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
// These sizes belong to the English GOG 1.03 installation. Check the largest
// components before starting Wine, including manual Device Portal uploads.
struct GamePart { const char* path; std::uintmax_t size; };
inline constexpr GamePart gameParts[] = {
    {"data/sounds.bif",194679056},
    {"data/models.bif",954052730},
    {"TexturePacks/swpc_tex_tpa.erf",399642722},
    {"TexturePacks/swpc_tex_gui.erf",111598685},
    {"streammusic/al_en_rmmtarlrg.wav",9781224},
    {"streammusic/57.wav",7516116},
    {"movies/hspace.bik",43366768},
    {"movies/01a.bik",42101388}
};
template<class Approve>
inline fs::path locate(const fs::path& state, Approve approve) {
    // Device Portal may expand the upload into an additional wrapper folder.
    std::vector<std::pair<fs::path,unsigned>> candidates;
    for(const auto* name:{"KOTOR1","KOTOR1_PC","game"})
        if(isFolder(state/name))candidates.emplace_back(state/name,0);

    std::string missing;
    bool unfinished=false, rejected=false;
    for(std::size_t i=0;i<candidates.size();++i) {
        auto [p,depth]=candidates[i];
        // The executable may already exist if setup was interrupted during
        // a repair. Do not start that copy while the importer owns it.
        if(fs::exists(fs::symlink_status(p/".k1-importing"))) {
            unfinished=true;
        } else if(plain(p/"swkotor.exe")) {
            bool ok=true;
            for(const auto* f:{"chitin.key","dialog.tlk","Mss32.dll","binkw32.dll",
                 "data/scripts.bif","data/2da.bif","data/templates.bif",
                 "modules/end_m01aa.rim","modules/end_m01aa_s.rim","modules/sta_m45ad_s.rim"}) {
                if(!plain(p/f)) {
                    if(missing.empty())missing=f;
                    ok=false;
                    break;
                }
            }
            for (auto part : gameParts) {
                std::error_code ec;
                if(!plain(p/part.path) || fs::file_size(p/part.path,ec)!=part.size || ec) {
                    if(missing.empty())missing=part.path;
                    ok=false;
                    break;
                }
            }
            if(ok) {
                // A stale manual copy can precede the imported one. Only
                // select a folder after its executable and DLLs pass.
                if(approve(p))return p;
                rejected=true;
            }
        }
        if(depth>=3)continue;
        for(const auto* child:{"KOTOR1","KOTOR1_PC","game","app","swkotor",
                                "Star Wars - Knights of the Old Republic"})
            if(isFolder(p/child))candidates.emplace_back(p/child,depth+1);
    }
    if(rejected)throw std::runtime_error("Check that swkotor.exe, Mss32.dll and binkw32.dll match your original GOG 1.03 copy.");
    if(unfinished)throw std::runtime_error("Game import incomplete. Restore the KOTOR1 pack files and reopen the game.");
    if(!missing.empty())throw std::runtime_error("Missing or incomplete PC game file: "+missing+".");
    throw std::runtime_error("Game data not found. Install the bundled edition, or put all KOTOR1_XX.k1pack files in LocalState and reopen the game.");
}
// The importer only checks layout. It must not attempt to reinstall over
// an existing copy solely because its executable or DLLs were modified.
inline fs::path locate(const fs::path& state) {
    return locate(state,[](const fs::path&){return true;});
}
inline void installSettings(const fs::path& game) {
    const auto file=game/"swkotor.ini";
    const auto temp=game/"swkotor.ini.k1tmp";
    // Preserve existing settings. An interrupted first run may have left
    // an empty INI, or only the temporary file. Recover on the next launch.
    const auto status=fs::symlink_status(file);
    if(fs::exists(status)) {
        if(!fs::is_regular_file(status))throw std::runtime_error("Check swkotor.ini in the PC game folder.");
        if(fs::file_size(file)>0)return;
    }
    const auto pending=fs::symlink_status(temp);
    if(fs::exists(pending)) {
        if(!fs::is_regular_file(pending))throw std::runtime_error("Check swkotor.ini.k1tmp in the PC game folder.");
        fs::remove(temp);
    }
    std::ofstream cfg(temp,std::ios::binary);
    cfg<<"[Display Options]\r\nFullScreen=1\r\nAllowWindowedMode=1\r\nWidth=1024\r\nHeight=768\r\n"
         "BitsPerPixels=32\r\nRefreshRate=60\r\nDisable Movies=0\r\nDisable Intro Movies=1\r\n\r\n"
         "[Graphics Options]\r\nFullScreen=1\r\nWidth=1024\r\nHeight=768\r\nRefreshRate=60\r\n"
         "Texture Quality=2\r\nV-Sync=1\r\nEnableHardwareMouse=0\r\nAnti Aliasing=0\r\nAnisotropy=0\r\n"
         "Frame Buffer=0\r\nSoft Shadows=0\r\nShadows=1\r\nGrass=1\r\n\r\n"
         "[Sound Options]\r\nDisable Sound=0\r\nSound Init=1\r\n\r\n"
         "[Game Options]\r\nAutoSave=1\r\nSubtitles=1\r\n";
    cfg.close();
    if(!cfg)throw std::runtime_error("Could not save the initial PC graphics settings.");
    fs::rename(temp,file);
}
inline std::vector<std::string> launch(const fs::path& state,const fs::path& installed,
                                       const fs::path& game) {
    if(!plain(installed/"Wine.zip"))throw std::runtime_error("Wine.zip missing from package.");
    auto profile=state/"K1Runtime";
    for(const auto& dir:{profile,game/"saves"}) {
        std::error_code ec;
        fs::create_directory(dir,ec);
        if(ec || !isFolder(dir))throw std::runtime_error("Cannot open the local "+dir.filename().string()+" folder.");
    }
    installSettings(game);
    return {(installed/"uwp.exe").string(),"-root",profile.string(),"-zip",
        (installed/"Wine.zip").string(),"-mount_drive",game.string(),"k","-w","/mnt/drive_k",
        "-resolution","1024x768","-log",(state/"K1-session.log").string(),
        "/bin/wine","/mnt/drive_k/swkotor.exe"};
}
}
