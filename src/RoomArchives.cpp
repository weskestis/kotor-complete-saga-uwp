// SPDX-License-Identifier: GPL-3.0-or-later
#include "RoomArchives.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <istream>
#include <locale>
#include <map>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace saga {
namespace {
namespace fs=std::filesystem;
using Byte=std::uint8_t;
using Bytes=std::vector<Byte>;
using U32=std::uint32_t;
using U64=std::uint64_t;

// PC KEY V1 and BIFF V1, as described by the BioWare KEY/BIF formats and
// reone's KeyReader, BifReader and ResType. Resource IDs use 12 + 20 bits.
constexpr std::array<U32,4> types{2002,3008,2016,3000}; // MDL, MDX, WOK, LYT
constexpr U32 MiB=1024*1024;
constexpr std::array<U32,4> limits{64*MiB,64*MiB,32*MiB,MiB/2};
constexpr U32 maxFiles=4096, maxRows=1u<<20, maxNames=65536;
constexpr U32 keyHeader=64, bifHeader=20, keyFileSize=12, keyRow=22, bifRow=16;

U32 u16(const Byte* p) {return U32(p[0])|(U32(p[1])<<8);}
U32 u32(const Byte* p) {return u16(p)|(u16(p+2)<<16);}

std::string fold(std::string name) {
    for(char& c:name) if(c>='A' && c<='Z')c=static_cast<char>(c-'A'+'a');
    return name;
}
std::string field(const Byte* p,std::size_t bytes) {
    std::string value;
    for(std::size_t i=0;i<bytes && p[i];++i) {
        if(p[i]<32 || p[i]>126)return {};
        value.push_back(static_cast<char>(p[i]));
    }
    return fold(std::move(value));
}

struct Files {
    const GameFile* key{};
    std::map<std::string,const GameFile*> bifs;
};

Files discover(const GameFiles& catalog) {
    Files files;
    for(const auto& file:catalog.files) {
        const auto dir=fold(file.path.parent_path().u8string());
        if(!dir.empty() && dir!="data")continue;
        const auto name=fold(file.path.filename().u8string());
        if(dir.empty() && name=="chitin.key")files.key=&file;
        if(name.size()<=4 || name.compare(name.size()-4,4,".bif")!=0)continue;
        // Prefer the PC data directory over a flat copy, regardless of USB order.
        if(dir=="data")files.bifs[name]=&file;
        else files.bifs.emplace(name,&file);
    }
    return files;
}

// A KEY string only selects an enumerated file. Never open a raw archive path.
const GameFile* matchBif(const Files& files,std::string name) {
    std::replace(name.begin(),name.end(),'\\','/');
    if(name.compare(0,5,"data/")==0)name.erase(0,5);
    if(name.empty() || name.find_first_of("/:")!=std::string::npos)return nullptr;
    const auto found=files.bifs.find(name);
    return found==files.bifs.end()?nullptr:found->second;
}

struct Input {
    std::unique_ptr<std::istream> file;
    U64 size;
    explicit Input(const GameFile& source) {
        if(!source.open || !(file=source.open()) || !file->seekg(0,std::ios::end))
            throw std::runtime_error("Game archive unavailable. Reconnect and rescan.");
        const std::streamoff end=file->tellg();
        if(end<0)throw std::runtime_error("Cannot open game archive");
        size=static_cast<U64>(end);
    }
    Bytes read(U64 pos,U32 count) {
        if(pos+count>size)throw std::runtime_error("Incomplete game archive");
        Bytes bytes(count);
        if(count && !file->seekg(static_cast<std::streamoff>(pos),std::ios::beg).read(
                reinterpret_cast<char*>(bytes.data()),static_cast<std::streamsize>(count)))
            throw std::runtime_error("Error reading game archive");
        return bytes;
    }
};

struct Record {
    std::shared_ptr<const GameFile> source;
    U32 index{}, start{}, length{};
};
struct Bif {
    Input in;
    U32 count{}, table{};
    explicit Bif(const GameFile& source):in(source) {
        auto h=in.read(0,bifHeader);
        count=u32(h.data()+8); table=u32(h.data()+16);
        if(std::memcmp(h.data(),"BIFFV1  ",8)!=0 || u32(h.data()+12)!=0 ||
           count>maxRows || table<bifHeader || U64(table)+count*bifRow>in.size)
            throw std::runtime_error("Expected a complete PC BIFF V1 archive");
    }
    bool valid(const Byte* row,std::size_t kind) const {
        const U32 start=u32(row+4), length=u32(row+8);
        return u32(row+12)==types[kind] && length>0 && length<=limits[kind] &&
               start>=bifHeader && U64(start)+length<=in.size &&
               (U64(start)+length<=table || start>=U64(table)+count*bifRow);
    }
};

Bytes payload(Bif& data,const Record& rec,std::size_t kind) {
    if(rec.index>=data.count)throw std::runtime_error("BIF changed. Rescan the folder.");
    const auto row=data.in.read(U64(data.table)+rec.index*bifRow,bifRow);
    if(!data.valid(row.data(),kind) || u32(row.data()+4)!=rec.start || u32(row.data()+8)!=rec.length)
        throw std::runtime_error("BIF changed. Rescan the folder.");
    return data.in.read(rec.start,rec.length);
}

struct Position {float x,y,z;};
using Positions=std::map<std::string,Position>;
void parseLayout(const Bytes& bytes,Positions& positions) {
    std::istringstream input(std::string(bytes.begin(),bytes.end()));
    input.imbue(std::locale::classic());
    std::string token;
    while(input>>token) {
        if(fold(token)!="roomcount")continue;
        unsigned count=0;
        if(!(input>>count) || count>4096)return;
        for(unsigned i=0;i<count && positions.size()<maxNames;++i) {
            Position pos{};
            if(!(input>>token>>pos.x>>pos.y>>pos.z))return;
            if(token.size()<=16 && std::abs(pos.x)<1000000 && std::abs(pos.y)<1000000 &&
               std::abs(pos.z)<1000000)positions.emplace(fold(token),pos);
        }
        break;
    }
}
} // namespace

struct RoomArchiveData {
    std::array<Record,3> records{};
};

std::vector<ArchiveRoom> findArchiveRooms(const fs::path& root) {
    return findArchiveRooms(localGameFiles(root));
}

std::vector<ArchiveRoom> findArchiveRooms(const GameFiles& catalog) {
    const auto files=discover(catalog);
    if(!files.key)return {};
    Input index(*files.key);
    if(index.size<keyHeader || index.size>32*MiB)throw std::runtime_error("Invalid chitin.key size");
    const auto key=index.read(0,static_cast<U32>(index.size));
    const auto* p=key.data();
    const U32 nFiles=u32(p+8), nKeys=u32(p+12), fileTable=u32(p+16), keys=u32(p+20);
    if(std::memcmp(p,"KEY V1  ",8)!=0 || nFiles>maxFiles || nKeys>maxRows ||
       fileTable<keyHeader || keys<keyHeader || U64(fileTable)+nFiles*keyFileSize>key.size() ||
       U64(keys)+nKeys*keyRow>key.size() ||
       (nFiles && nKeys && fileTable<keys+nKeys*keyRow && keys<fileTable+nFiles*keyFileSize))
        throw std::runtime_error("Invalid PC chitin.key header or tables");

    // Group wanted keys by BIF, so each directory is read just once.
    std::vector<std::vector<U32>> slots(nFiles);
    for(U32 i=0;i<nKeys;++i) {
        const auto* item=p+keys+i*keyRow;
        const auto bif=u32(item+18)>>20;
        if(bif<nFiles && std::find(types.begin(),types.end(),u16(item+16))!=types.end())
            slots[bif].push_back(i);
    }

    Positions positions;
    U32 layoutBudget=8*MiB, rowBudget=2*maxRows, layoutCount=0;
    std::map<std::string,RoomArchiveData> groups;
    for(U32 i=0;i<nFiles;++i) {
        if(slots[i].empty())continue;
        const auto* entry=p+fileTable+i*keyFileSize;
        const auto off=u32(entry+4), len=u16(entry+8);
        if(off<keyHeader || len>512 || U64(off)+len>key.size())continue;
        const auto* file=matchBif(files,field(p+off,len));
        if(!file)continue;
        try {
            Bif archive(*file);
            if(archive.count>rowBudget)continue;
            rowBudget-=archive.count;
            const auto table=archive.in.read(archive.table,archive.count*bifRow);
            // The catalog may be temporary. Keep the opener, not a live handle,
            // and share one copy across all matching rooms from this BIF.
            auto source=std::make_shared<const GameFile>(*file);
            for(const auto slot:slots[i]) {
                const auto* item=p+keys+slot*keyRow;
                const auto ordinal=u32(item+18)&0xfffffu;
                if(ordinal>=archive.count)continue;
                const auto kind=static_cast<std::size_t>(
                    std::find(types.begin(),types.end(),u16(item+16))-types.begin());
                const auto* row=table.data()+ordinal*bifRow;
                if(!archive.valid(row,kind))continue;
                const auto start=u32(row+4), length=u32(row+8);
                if(kind==3) {
                    if(length<=layoutBudget && layoutCount<4096) {
                        ++layoutCount;layoutBudget-=length;
                        parseLayout(archive.in.read(start,length),positions);
                    }
                    continue;
                }
                const auto name=field(item,16);
                if(name.empty() || name.find_first_of("/\\:")!=std::string::npos)continue;
                if(groups.size()>=maxNames && !groups.count(name))continue;
                auto& rec=groups[name].records[kind];
                if(!rec.source)rec={source,ordinal,start,length};
            }
        } catch(const std::runtime_error&) {
            // Partial uploads and missing optional BIFs must not hide other rooms.
            continue;
        }
    }
    std::vector<ArchiveRoom> rooms;
    for(const auto& item:groups) {
        const auto& refs=item.second.records;
        if(!refs[0].source || !refs[1].source || !refs[2].source)continue;
        ArchiveRoom room;
        room.name=item.first;
        room.refs=std::make_shared<const RoomArchiveData>(item.second);
        const auto pos=positions.find(item.first);
        if(pos!=positions.end()) {
            room.hasLayout=true;
            room.x=pos->second.x;room.y=pos->second.y;room.z=pos->second.z;
        }
        rooms.push_back(std::move(room));
    }
    return rooms;
}

RoomBytes readArchiveRoom(const ArchiveRoom& entry) {
    if(!entry.refs)throw std::runtime_error("Missing archive reference");
    // Open each participating BIF once per selection and revalidate its rows.
    std::map<const GameFile*,std::unique_ptr<Bif>> opened;
    auto load=[&](std::size_t kind) {
        const auto& rec=entry.refs->records[kind];
        if(!rec.source)throw std::runtime_error("Missing archive reference");
        auto& archive=opened[rec.source.get()];
        if(!archive)archive=std::make_unique<Bif>(*rec.source);
        return payload(*archive,rec,kind);
    };
    return {load(0),load(1),load(2)};
}
} // namespace saga
