// SPDX-License-Identifier: GPL-3.0-or-later
#include "GameFiles.hpp"
#include "RoomZip.hpp"
#include <fstream>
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
GameFiles localGameFiles(const fs::path& root) {
    if(!directory(root))throw std::runtime_error("Game folder unavailable. Check LocalState.");
    GameFiles result;
    const auto nameOfRoot=folded(root.filename().empty()?root.parent_path().filename():root.filename());
    const unsigned zipGame=nameOfRoot=="kotor1"?1u:nameOfRoot=="kotor2"?2u:0u;
    bool foundZip=false;
    std::vector<fs::path> children;
    std::size_t visited=0;
    auto scan=[&](const fs::path& sub) {
        const auto folder=sub.empty()?root:root/sub;
        if(!directory(folder))throw std::runtime_error("Game folder changed. Press A to rescan.");
        std::error_code ec;
        fs::directory_iterator it(folder,ec),end;
        for(;!ec && it!=end;it.increment(ec)) {
            if(++visited>32768)throw std::runtime_error("Too many entries in game folder.");
            const auto status=it->symlink_status(ec);
            if(ec)break;
            const auto name=it->path().filename();
            if(sub.empty() && fs::is_directory(status) && gameSubfolder(name))
                children.push_back(name);
            if(!fs::is_regular_file(status))continue;
            if(zipGame && (sub.empty() || folded(sub)=="rooms") && folded(name.extension())==".zip")
                foundZip=true;
            else if(!supportedFile(name))continue;
            const auto rel=sub/name;
            result.files.push_back({rel,[root,rel]() -> std::unique_ptr<std::istream> {
                const auto path=root/rel;
                std::error_code error;
                if(!directory(root) || !directory(path.parent_path()) ||
                   !fs::is_regular_file(fs::symlink_status(path,error)))
                    throw std::runtime_error("Game file unavailable. Press A to rescan.");
                auto file=std::make_unique<std::ifstream>(path,std::ios::binary);
                if(!*file)throw std::runtime_error("Cannot read game file. Press A to rescan.");
                return file;
            }});
        }
        if(ec)throw std::runtime_error("Cannot read game folder. Check LocalState.");
    };
    scan({});
    for(const auto& child:children)scan(child);
    if(foundZip)appendRoomZips(result,zipGame);
    return result;
}
}
