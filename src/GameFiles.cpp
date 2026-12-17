// SPDX-License-Identifier: GPL-3.0-or-later
#include "GameFiles.hpp"
#include "RoomZip.hpp"
#include <algorithm>
#include <cstdint>
#include <fstream>
#include <utility>
#include <stdexcept>
#include <string>

namespace saga {
namespace fs=std::filesystem;
namespace {
std::string folded(const fs::path& path) {
    auto name=path.u8string();
    for(char& c:name)if(c>='A' && c<='Z')c=char(c-'A'+'a');
    return name;
}
bool directory(const fs::path& path) {
    std::error_code ec;
    return fs::is_directory(fs::symlink_status(path,ec));
}
}
bool gameSubfolder(const fs::path& name) {
    const auto dir=folded(name);
    return dir=="rooms" || dir=="override" || dir=="texturepacks" || dir=="data";
}
bool supportedFile(const fs::path& name) {
    const auto ext=folded(name.extension());
    if(ext==".kact" || ext==".k1s" || ext==".k1a" || ext==".kmv")return true;
    return ext==".mdl" || ext==".mdx" || ext==".wok" || ext==".lyt" ||
           ext==".bif" || ext==".erf" || ext==".tpc" || ext==".tga" ||
           folded(name.filename())=="chitin.key";
}
namespace {
GameFile physical(const fs::path& root,const fs::path& rel,const fs::path& label) {
    return {label,[root,rel]() -> std::unique_ptr<std::istream> {
        auto parent=root;
        if(!directory(parent))throw std::runtime_error("Game folder unavailable. Rescan.");
        for(const auto& sub:rel.parent_path()) {
            parent/=sub;
            if(!directory(parent))throw std::runtime_error("Game folder changed. Rescan.");
        }
        const auto path=root/rel;
        std::error_code error;
        if(!fs::is_regular_file(fs::symlink_status(path,error)))
            throw std::runtime_error("Game file unavailable. Rescan.");
        auto file=std::make_unique<std::ifstream>(path,std::ios::binary);
        if(!*file)throw std::runtime_error("Cannot read game file. Rescan.");
        return file;
    }};
}

GameFiles scanFiles(const fs::path& root,unsigned game,bool portal,std::string* log) {
    GameFiles result;
    struct Folder {fs::path sub; unsigned depth;};
    std::vector<Folder> folders;
    const auto own="kotor"+std::to_string(game);
    const auto other=game==1?"kotor2":"kotor1";
    if(directory(root))folders.push_back({{},0});
    else if(!portal)throw std::runtime_error("Game folder unavailable. Check LocalState.");
    if(portal)folders.push_back({{},1}); // scan only named packs at the app root
    std::size_t visited=0,uploads=0;
    bool rar=false,partial=false;
    struct Pack { GameFile file; std::uintmax_t bytes; bool prologue; };
    std::vector<Pack> packs;
    for(std::size_t i=0;i<folders.size();++i) {
        const auto folder=folders[i];
        const bool atState=folder.depth && folder.sub.empty();
        const auto base=atState?root.parent_path():root;
        const auto dir=folder.sub.empty()?base:base/folder.sub;
        if(!directory(dir))throw std::runtime_error("Game folder changed. Press A to rescan.");
        std::error_code ec;
        fs::directory_iterator it(dir,ec),end;
        for(;!ec && it!=end;it.increment(ec)) {
            if(++visited>32768)throw std::runtime_error("Too many entries in game folder.");
            const auto status=it->symlink_status(ec);
            if(ec)break;
            const auto name=it->path().filename();
            const auto key=folded(name);
            const auto rel=folder.sub/name;
            if(atState && key.rfind(own+"_",0)!=0)continue;
            if(fs::is_directory(status)) {
                if(!atState && key!=other && ((portal && folder.depth<4) ||
                   (!folder.depth && gameSubfolder(name))))folders.push_back({rel,folder.depth+1});
                continue;
            }
            if(!fs::is_regular_file(status))continue;
            const auto ext=folded(name.extension());
            if(portal && key.rfind(other,0)==0)continue;
            ++uploads;
            rar|=ext==".rar";
            partial|=ext==".part" || ext==".crdownload" || ext==".tmp";
            const bool named=key.rfind(own+"_prologue",0)==0;
            bool zip=ext==".zip";
            // Some Android downloaders append .bin or drop the extension.
            // Give the archive a virtual label, leaving the user's file untouched.
            if(portal && !zip && (ext==".bin" || ext.empty() || ext==".download")) {
                std::ifstream input(it->path(),std::ios::binary);
                char sig[4]{};
                zip=named || (input.read(sig,4) && std::string(sig,4)=="PK\x03\x04");
            }
            if(game && zip && (portal || !folder.depth || folded(folder.sub)=="rooms")) {
                std::error_code sizeError;
                const auto bytes=it->file_size(sizeError);
                auto label=name;
                if(ext!=".zip")label+=".zip";
                packs.push_back({physical(base,rel,label),sizeError?0:bytes,named});
                if(log && packs.size()<=8)*log+=" "+(atState?std::string{}:own+"/")+
                    rel.generic_u8string()+" ("+(sizeError?"unknown":std::to_string(bytes))+" bytes)";
                continue;
            }
            if(atState || !supportedFile(name))continue;
            // Normalize extracted KOTOR1/KOTOR1/Rooms and similar wrappers.
            const auto parent=folder.sub.filename();
            if(folder.depth && !gameSubfolder(parent) && folded(parent)!=own &&
               folded(parent).rfind(own+"_prologue",0)!=0)continue;
            const auto label=gameSubfolder(parent)?parent/name:name;
            result.files.push_back(physical(base,rel,label));
        }
        if(ec)throw std::runtime_error("Cannot read game folder. Check LocalState.");
    }
    if(log)*log+=" uploads="+std::to_string(uploads)+" packs="+std::to_string(packs.size())+
                 " loose="+std::to_string(result.files.size());
    // With an old room pack or a broken duplicate present, try the complete
    // prologue first. Loose overrides still take priority over ZIP members.
    std::stable_sort(packs.begin(),packs.end(),[](const Pack& a,const Pack& b) {
        return a.prologue!=b.prologue?a.prologue:a.bytes>b.bytes;
    });
    for(auto& p:packs)result.files.push_back(std::move(p.file));
    if(!packs.empty()) {
        if(portal)result.roomHint="ZIP found. No complete rooms inside. Check the pack.";
        try {appendRoomZips(result,game);}
        catch(const std::runtime_error& e) {
            if(!portal || packs.size()!=1)throw;
            throw std::runtime_error(std::to_string(packs.front().bytes)+" bytes. "+e.what());
        }
    } else if(portal && game==1) {
        if(partial)result.roomHint="Upload unfinished. Wait for the ZIP, then press LB.";
        else if(rar)result.roomHint="Found RAR files. Use KOTOR1_Prologue.zip intact.";
        else if(!uploads)result.roomHint="No ZIP visible in LocalState/KOTOR1. Check Device Portal.";
        else result.roomHint=std::to_string(uploads)+" file(s), no ZIP or rooms. Check KOTOR1_Prologue.zip.";
    }
    return result;
}
}
GameFiles localGameFiles(const fs::path& root) {
    const auto name=folded(root.filename().empty()?root.parent_path().filename():root.filename());
    return scanFiles(root,name=="kotor1"?1u:name=="kotor2"?2u:0u,false,nullptr);
}
GameFiles portalGameFiles(const fs::path& state,unsigned game,std::string* log) {
    if(game!=1 && game!=2)throw std::runtime_error("Choose KOTOR1 or KOTOR2.");
    return scanFiles(state/(game==1?"KOTOR1":"KOTOR2"),game,true,log);
}
}
