// SPDX-License-Identifier: GPL-3.0-or-later
#include "RoomLoader.hpp"
#include "RoomArchives.hpp"
#include "RoomModel.hpp"
#include "RoomWalk.hpp"
#include "TexturePack.hpp"

#include <algorithm>
#include <cmath>
#include <istream>
#include <iterator>
#include <memory>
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
    const GameFile *mdl{},*mdx{},*wok{};
    bool complete() const { return mdl && mdx && wok; }
};
struct Files {
    std::map<std::string,Triple> loose;
    std::vector<const GameFile*> textures,packs,layouts;
};

int priority(const GameFile& file) {
    const auto dir=lower(file.path.parent_path().u8string());
    return dir=="override"?0:dir=="rooms"?1:2;
}

// Relative paths are labels only. All reads go through the supplied open
// callbacks so a brokered USB catalog never requires direct path access.
Files discover(const GameFiles& source) {
    if(source.files.size()>32768)throw std::runtime_error("Too many files in game folder.");
    Files files;
    for(const auto& file:source.files) {
        const auto& path=file.path;
        const auto dir=lower(path.parent_path().u8string());
        if(!dir.empty() && dir!="rooms" && dir!="override" && dir!="texturepacks")continue;
        const auto ext=lower(path.extension().u8string());
        if(ext==".tga" || ext==".tpc")files.textures.push_back(&file);
        else if(ext==".erf")files.packs.push_back(&file);
        else if(ext==".lyt")files.layouts.push_back(&file);
        else if(dir!="texturepacks" && (ext==".mdl" || ext==".mdx" || ext==".wok")) {
            auto& set=files.loose[lower(path.stem().u8string())];
            auto& slot=ext==".mdl"?set.mdl:ext==".mdx"?set.mdx:set.wok;
            if(!slot || priority(file)<priority(*slot))slot=&file;
        }
    }
    // Prefer loose replacements over base packs. Alphabetical ERF order
    // selects the high-resolution A pack before B/C variants.
    auto order=[](const GameFile* a,const GameFile* b) {
        const int pa=priority(*a),pb=priority(*b);
        return pa==pb?lower(a->path.filename().u8string())<lower(b->path.filename().u8string()):pa<pb;
    };
    for(auto* list:{&files.textures,&files.packs,&files.layouts})
        std::sort(list->begin(),list->end(),order);
    return files;
}

std::unique_ptr<std::istream> openFile(const GameFile& file) {
    if(!file.open)throw std::runtime_error("Room file unavailable.");
    auto input=file.open();
    if(!input || !*input)throw std::runtime_error("Cannot open room file. Check storage.");
    return input;
}
std::size_t fileSize(std::istream& input,std::size_t limit) {
    input.seekg(0,std::ios::end);
    const std::streamoff size=input.tellg();
    if(size<=0 || static_cast<std::uint64_t>(size)>limit)
        throw std::runtime_error("Room file missing, empty or too large.");
    return static_cast<std::size_t>(size);
}
std::vector<std::uint8_t> bytes(const GameFile& file,std::size_t limit) {
    auto input=openFile(file);
    std::vector<std::uint8_t> data(fileSize(*input,limit));
    if(!input->seekg(0,std::ios::beg).read(reinterpret_cast<char*>(data.data()),static_cast<std::streamsize>(data.size())))
        throw std::runtime_error("Incomplete room data. Check storage.");
    return data;
}
RoomBytes readLoose(const Triple& files) {
    return {bytes(*files.mdl,32*MiB),bytes(*files.mdx,64*MiB),bytes(*files.wok,16*MiB)};
}

// A .lyt is an ASCII area layout. Each line in the roomcount section
// contains a room identifier followed by its world-space XYZ translation.
using Layout=std::map<std::string,Vec3>;
bool layoutOffset(const Files& files,const std::string& name,Vec3& offset,Layout& layout) {
    std::size_t budget=8*MiB,attempts=0;
    for(const auto* file:files.layouts) {
        if(!budget || ++attempts>512)break;
        try {
            auto raw=bytes(*file,(std::min)(budget,MiB));
            budget-=raw.size();
            std::istringstream lines(std::string(raw.begin(),raw.end()));
            std::string line,id;
            Layout parsed;
            unsigned remaining=0;
            while(std::getline(lines,line)) {
                std::istringstream row(line);
                if(!(row>>id))continue;
                if(lower(id)=="roomcount") {
                    if(!(row>>remaining) || remaining>4096)break;
                } else if(remaining) {
                    --remaining;
                    if(id.size()>64 || id=="****")continue;
                    Vec3 pos{};
                    if(row>>pos.x>>pos.y>>pos.z && std::abs(pos.x)<100000 &&
                       std::abs(pos.y)<100000 && std::abs(pos.z)<100000)
                        parsed.emplace(lower(id),pos);
                }
            }
            const auto primary=parsed.find(name);
            if(primary!=parsed.end()) {
                offset=primary->second;
                layout=std::move(parsed);
                return true;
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

void translate(Room& room,Vec3 offset) {
    for(auto& part:room.parts)for(auto& v:part.vertices) {
        v.position.x+=offset.x;v.position.y+=offset.y;v.position.z+=offset.z;
    }
}

// Loose rooms from the same layout share world-space collision vertices.
// Keep the selected room first for spawn. Do not join two unrelated layouts
// just because their files happen to occupy the same directory.
void joinLayout(RoomLoad& result,const Files& files,const Layout& layout,bool sequel) {
    auto& target=result.room;
    target.startingFaces=target.walk.size();
    std::size_t bytesLeft=128*MiB, vertices=0, indices=0, attempts=0;
    for(const auto& part:target.parts) {
        vertices+=part.vertices.size();
        indices+=part.indices.size();
    }
    for(const auto& pair:layout) {
        if(pair.first==target.name)continue;
        const auto found=files.loose.find(pair.first);
        if(found==files.loose.end())continue;
        const auto& f=found->second;
        if(!f.mdl || !f.mdx)continue;
        if(++attempts>48 || !bytesLeft) {
            result.warning+="Area size limit reached. ";
            break;
        }
        try {
            auto read=[&](const GameFile& file,std::size_t limit) {
                auto b=bytes(file,(std::min)(limit,bytesLeft));
                bytesLeft-=b.size();
                return b;
            };
            Room next;
            // A model without a WOK may be scenery outside the walkable area.
            if(f.wok)next.walk=decodeWalkmesh(read(*f.wok,16*MiB));
            const auto mdl=read(*f.mdl,32*MiB);
            const auto mdx=read(*f.mdx,64*MiB);
            decodeRoomModel(next,mdl,mdx,sequel);
            std::size_t v=0,i=0;
            for(const auto& part:next.parts) {
                v+=part.vertices.size();
                i+=part.indices.size();
            }
            if(v+vertices>2000000 || i+indices>8000000 ||
               next.parts.size()+target.parts.size()>8192 ||
               next.walk.size()+target.walk.size()>131072) {
                result.warning+="Area geometry limit reached. ";
                break;
            }
            translate(next,pair.second);
            target.parts.insert(target.parts.end(),std::make_move_iterator(next.parts.begin()),
                                std::make_move_iterator(next.parts.end()));
            if(!next.walk.empty()) {
                target.walk.insert(target.walk.end(),next.walk.begin(),next.walk.end());
                ++result.areaRooms;
            }
            vertices+=v;indices+=i;
        } catch(const std::runtime_error&) {
            if(result.warning.find("Some neighbors")==std::string::npos)
                result.warning+="Some neighbors unavailable. ";
        }
    }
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
    auto load=[&](std::istream& file,const TextureEntry& entry) {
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
    for(const auto* texture:files.textures) {
        if(finished())break;
        const auto name=lower(texture->path.stem().u8string());
        if(!pending.count(name))continue;
        try {
            auto file=openFile(*texture);
            const auto len=fileSize(*file,96*MiB);
            load(*file,{name,lower(texture->path.extension().u8string())==".tpc",0,
                        static_cast<std::uint32_t>(len)});
        }catch(const std::runtime_error&){} // Optional media can be disconnected.
    }
    std::size_t packs=0;
    for(const auto* pack:files.packs) {
        if(finished() || ++packs>32)break;
        try {
            auto file=openFile(*pack);
            for(const auto& entry:readTextureIndex(*file)) {
                if(finished())break;
                load(*file,entry);
            }
        }catch(const std::runtime_error&){}
    }
    if(!pending.empty())warning+="Missing textures: "+std::to_string(pending.size())+". ";
}

} // namespace

RoomLoad loadRoom(const fs::path& localState,unsigned game,int index,int direction) {
    if(game!=1 && game!=2)throw std::runtime_error("Choose KOTOR1 or KOTOR2.");
    return loadRoom(portalGameFiles(localState,game),game,index,direction);
}

RoomLoad loadRoom(const GameFiles& gameFiles,unsigned game,int index,int direction) {
    if(game!=1 && game!=2)throw std::runtime_error("Choose KOTOR1 or KOTOR2.");
    const auto files=discover(gameFiles);
    std::vector<ArchiveRoom> archive;
    try {archive=findArchiveRooms(gameFiles);}
    catch(const std::runtime_error&) {
        if(files.loose.empty())throw;
    }
    struct Candidate {std::string name; const Triple* loose; const ArchiveRoom* packed;};
    std::vector<Candidate> rooms;
    for(const auto& pair:files.loose)if(pair.second.complete())
        rooms.push_back({pair.first,&pair.second,nullptr});
    for(const auto& entry:archive)
        rooms.push_back({lower(entry.name),nullptr,&entry});
    if(rooms.empty())throw std::runtime_error(gameFiles.roomHint.empty()?
        "No complete rooms. Check the selected game folder.":gameFiles.roomHint);
    const auto count=static_cast<long long>(rooms.size());
    std::size_t pos=static_cast<std::size_t>((index%count+count)%count);
    if(game==1 && !direction && std::any_of(gameFiles.files.begin(),gameFiles.files.end(),
       [](const GameFile& f){return lower(f.path.generic_u8string())=="data/campaign.k1s";})) {
        const auto start=std::find_if(rooms.begin(),rooms.end(),
            [](const Candidate& r){return r.name=="m01aa_01a";});
        if(start!=rooms.end())pos=static_cast<std::size_t>(start-rooms.begin());
    }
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
            Layout layout;
            if(!layoutOffset(files,source.name,offset,layout)) {
                if(source.packed && source.packed->hasLayout)
                    offset={source.packed->x,source.packed->y,source.packed->z};
                else if(!inferOffset(room,model,low,high,offset))
                    result.warning+="No layout. Alignment estimated. ";
            }
            translate(room,offset);
            if(source.loose && layout.size()>1)joinLayout(result,files,layout,game==2);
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
