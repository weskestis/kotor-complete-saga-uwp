// SPDX-License-Identifier: GPL-3.0-or-later
#include "RoomLoader.hpp"
#include "RoomArchives.hpp"
#include "RoomModel.hpp"
#include "RoomWalk.hpp"
#include "TexturePack.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace saga {
namespace {
namespace fs=std::filesystem;
constexpr std::size_t MiB=1024*1024;

std::string lower(std::string s) {
    for(auto& c:s)if(c>='A' && c<='Z')c=static_cast<char>(c-'A'+'a');
    return s;
}
struct Triple {
    fs::path mdl,mdx,wok;
    bool complete() const { return !mdl.empty() && !mdx.empty() && !wok.empty(); }
};
struct Files {
    std::map<std::string,Triple> loose;
    std::vector<fs::path> textures,packs,layouts;
};

// Only paths discovered inside the chosen game folder are opened. Neither
// model texture identifiers nor names inside archives become filesystem paths.
Files discover(const fs::path& root) {
    std::error_code ec;
    if(!fs::is_directory(fs::symlink_status(root,ec)))
        throw std::runtime_error("Game folder unavailable. Check LocalState.");
    std::map<std::string,fs::path> dirs;
    std::size_t visited=0;
    Files files;
    auto scan=[&](const fs::path& dir,bool top,bool allowModels) {
        fs::directory_iterator it(dir,ec),end;
        for(;!ec && it!=end;it.increment(ec)) {
            if(++visited>32768)throw std::runtime_error("Too many files in game folder.");
            const auto status=it->symlink_status(ec);
            if(ec)break;
            const auto& path=it->path();
            if(top && fs::is_directory(status)) {
                dirs.emplace(lower(path.filename().u8string()),path);
                continue;
            }
            if(!fs::is_regular_file(status))continue;
            const auto ext=lower(path.extension().u8string());
            if(ext==".tga" || ext==".tpc")files.textures.push_back(path);
            else if(ext==".erf")files.packs.push_back(path);
            else if(ext==".lyt")files.layouts.push_back(path);
            else if(allowModels && (ext==".mdl" || ext==".mdx" || ext==".wok")) {
                auto& set=files.loose[lower(path.stem().u8string())];
                if(ext==".mdl")set.mdl=path;
                else if(ext==".mdx")set.mdx=path;
                else set.wok=path;
            }
        }
        if(ec)throw std::runtime_error("Cannot scan game folder. Check uploads.");
    };
    scan(root,true,true);
    for(const std::string name:{"rooms","override","texturepacks"}) {
        const auto sub=dirs.find(name);
        if(sub!=dirs.end())scan(sub->second,false,name!="texturepacks");
    }
    // Prefer loose replacements over base packs. Alphabetical ERF order
    // selects the high-resolution A pack before B/C variants.
    auto priority=[](const fs::path& path) {
        const auto dir=lower(path.parent_path().filename().u8string());
        return dir=="override"?0:dir=="rooms"?1:2;
    };
    auto order=[&](const fs::path& a,const fs::path& b) {
        const int pa=priority(a),pb=priority(b);
        return pa==pb?lower(a.filename().u8string())<lower(b.filename().u8string()):pa<pb;
    };
    for(auto* list:{&files.textures,&files.packs,&files.layouts})
        std::sort(list->begin(),list->end(),order);
    return files;
}

std::vector<std::uint8_t> bytes(const fs::path& path,std::size_t limit) {
    std::ifstream input(path,std::ios::binary|std::ios::ate);
    const std::streamoff size=input.tellg();
    if(size<=0 || static_cast<std::uint64_t>(size)>limit)
        throw std::runtime_error("Room file missing, empty or too large.");
    std::vector<std::uint8_t> data(static_cast<std::size_t>(size));
    if(!input.seekg(0).read(reinterpret_cast<char*>(data.data()),size))
        throw std::runtime_error("Incomplete room upload.");
    return data;
}
RoomBytes readLoose(const Triple& paths) {
    return {bytes(paths.mdl,32*MiB),bytes(paths.mdx,64*MiB),bytes(paths.wok,16*MiB)};
}

// A .lyt is an ASCII area layout. Each line in the roomcount section
// contains a room identifier followed by its world-space XYZ translation.
bool layoutOffset(const Files& files,const std::string& name,Vec3& offset) {
    std::size_t budget=8*MiB,attempts=0;
    for(const auto& path:files.layouts) {
        if(!budget || ++attempts>512)break;
        try {
            auto raw=bytes(path,(std::min)(budget,MiB));
            budget-=raw.size();
            std::istringstream lines(std::string(raw.begin(),raw.end()));
            std::string line,id;
            unsigned remaining=0;
            while(std::getline(lines,line)) {
                std::istringstream row(line);
                if(!(row>>id))continue;
                if(lower(id)=="roomcount") {
                    if(!(row>>remaining) || remaining>4096)break;
                } else if(remaining) {
                    --remaining;
                    if(lower(id)!=name)continue;
                    Vec3 pos{};
                    if(row>>pos.x>>pos.y>>pos.z && std::abs(pos.x)<1e6f &&
                       std::abs(pos.y)<1e6f && std::abs(pos.z)<1e6f) {
                        offset=pos;
                        return true;
                    }
                }
            }
        } catch(const std::runtime_error&) {} // Optional files may still be uploading.
    }
    return false;
}

Vec3 difference(Vec3 a,Vec3 b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
Vec3 midpoint(Vec3 a,Vec3 b){return {(a.x+b.x)*.5f,(a.y+b.y)*.5f,(a.z+b.z)*.5f};}

// WOK coordinates are already in world space. Shift only the visible model.
// Its hidden AABB geometry normally duplicates the WOK, including its walls.
bool inferOffset(const Room& room,ModelWalkBounds model,Vec3 low,Vec3 high,Vec3& offset) {
    if(model.valid) {
        const auto a=difference(low,model.low),b=difference(high,model.high);
        const auto error=difference(a,b);
        if(std::abs(error.x)<.1f && std::abs(error.y)<.1f && std::abs(error.z)<.1f) {
            offset=midpoint(a,b);
            return true;
        }
    }
    // An exported mesh can omit the hidden AABB node. Leave a matching
    // local/world pair alone. Recenter separated geometry as a last resort.
    model={};
    for(const auto& part:room.parts)for(const auto& v:part.vertices) {
        auto p=v.position;
        if(!model.valid)model={p,p,true};
        model.low.x=(std::min)(model.low.x,p.x); model.high.x=(std::max)(model.high.x,p.x);
        model.low.y=(std::min)(model.low.y,p.y); model.high.y=(std::max)(model.high.y,p.y);
        model.low.z=(std::min)(model.low.z,p.z); model.high.z=(std::max)(model.high.z,p.z);
    }
    if(!model.valid)throw std::runtime_error("Room has no visible geometry.");
    const auto& floor=room.walk.front();
    const Vec3 point{(floor.a.x+floor.b.x+floor.c.x)/3,(floor.a.y+floor.b.y+floor.c.y)/3,
                     (floor.a.z+floor.b.z+floor.c.z)/3};
    offset={};
    if(point.x<model.low.x-.1f || point.x>model.high.x+.1f ||
       point.y<model.low.y-.1f || point.y>model.high.y+.1f ||
       point.z<model.low.z-.25f || point.z>model.high.z+.25f) {
        offset=difference(midpoint(low,high),midpoint(model.low,model.high));
        offset.z=low.z-model.low.z;
    }
    return false;
}

void loadMaterials(Room& room,const Files& files,std::string& warning) {
    std::set<std::string> pending;
    for(auto& part:room.parts) {
        auto& key=part.texture;
        key=lower(key);
        if(key=="null" || key=="****")key.clear();
        if(!key.empty())pending.insert(key);
    }
    if(pending.empty())return;
    std::size_t memory=128*MiB,io=256*MiB,attempts=0;
    auto finished=[&] {return pending.empty() || memory<4 || !io ||
                              attempts>=512 || room.textures.size()>=256;};
    auto load=[&](std::ifstream& file,const TextureEntry& entry) {
        const auto name=lower(entry.name);
        if(!pending.count(name) || entry.size>io)return;
        ++attempts;
        io-=entry.size;
        try {
            auto image=decodeTexture(readTexture(file,entry),entry.tpc);
            if(image.rgba.size()>memory)return;
            memory-=image.rgba.size();
            room.textures.emplace(name,std::move(image));
            pending.erase(name);
        }catch(const std::runtime_error&){} // Try another source for this material.
    };
    for(const auto& path:files.textures) {
        if(finished())break;
        const auto name=lower(path.stem().u8string());
        if(!pending.count(name))continue;
        std::error_code ec;
        const auto len=fs::file_size(path,ec);
        if(ec || !len || len>96*MiB)continue;
        std::ifstream file(path,std::ios::binary);
        load(file,{name,lower(path.extension().u8string())==".tpc",0,static_cast<std::uint32_t>(len)});
    }
    std::size_t packs=0;
    for(const auto& path:files.packs) {
        if(finished() || ++packs>32)break;
        try {
            std::ifstream file(path,std::ios::binary);
            for(const auto& entry:readTextureIndex(file)) {
                if(finished())break;
                load(file,entry);
            }
        }catch(const std::runtime_error&){}
    }
    if(!pending.empty())warning+="Missing textures: "+std::to_string(pending.size())+". ";
}

} // namespace

RoomLoad loadRoom(const fs::path& localState,unsigned game,int index,int direction) {
    if(game!=1 && game!=2)throw std::runtime_error("Choose KOTOR1 or KOTOR2.");
    const auto root=localState/(game==1?"KOTOR1":"KOTOR2");
    const auto files=discover(root);
    std::vector<ArchiveRoom> archive;
    try {archive=findArchiveRooms(root);}
    catch(const std::runtime_error&) {
        if(files.loose.empty())throw;
    }
    struct Candidate {std::string name; const Triple* loose; const ArchiveRoom* packed;};
    std::vector<Candidate> rooms;
    for(const auto& pair:files.loose)if(pair.second.complete())
        rooms.push_back({pair.first,&pair.second,nullptr});
    for(const auto& entry:archive)
        rooms.push_back({lower(entry.name),nullptr,&entry});
    if(rooms.empty())throw std::runtime_error("Add matching MDL, MDX and WOK files or chitin.key and models.bif.");
    const auto count=static_cast<long long>(rooms.size());
    std::size_t pos=static_cast<std::size_t>((index%count+count)%count);
    std::string error;
    for(std::size_t i=0;i<rooms.size() && i<8;++i) {
        const auto& source=rooms[pos];
        try {
            RoomLoad result;
            result.count=rooms.size(); result.index=pos;
            auto& room=result.room;
            ModelWalkBounds model;
            Vec3 low,high,offset{};
            {
                RoomBytes data=source.loose?readLoose(*source.loose):readArchiveRoom(*source.packed);
                room.walk=decodeWalkmesh(data.wok,&low,&high);
                if(room.walk.empty())throw std::runtime_error("No walkable surfaces.");
                decodeRoomModel(room,data.mdl,data.mdx,game==2,&model);
            }
            if(room.parts.empty())throw std::runtime_error("No visible room geometry.");
            room.name=source.name;
            if(i)result.warning="Skipped "+std::to_string(i)+" room(s). ";
            if(!layoutOffset(files,source.name,offset)) {
                if(source.packed && source.packed->hasLayout)
                    offset={source.packed->x,source.packed->y,source.packed->z};
                else if(!inferOffset(room,model,low,high,offset))
                    result.warning+="No layout. Alignment estimated. ";
            }
            for(auto& part:room.parts)for(auto& v:part.vertices) {
                v.position.x+=offset.x;v.position.y+=offset.y;v.position.z+=offset.z;
            }
            loadMaterials(room,files,result.warning);
            return result;
        }catch(const std::runtime_error& e) {
            error=source.name+": "+e.what();
            pos=(pos+(direction<0?rooms.size()-1:1))%rooms.size();
        }
    }
    throw std::runtime_error("Cannot load room "+error);
}
}
