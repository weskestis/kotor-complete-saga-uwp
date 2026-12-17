// SPDX-License-Identifier: GPL-3.0-or-later
#include "RoomZip.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <set>
#include <stdexcept>
#include <streambuf>
#include <string>
#include <utility>

namespace saga {
namespace {
namespace fs=std::filesystem;
using Byte=std::uint8_t;
using Bytes=std::vector<Byte>;
using U32=std::uint32_t;
using U64=std::uint64_t;
constexpr std::size_t maxFiles=32768;
constexpr U32 MiB=1024*1024;
constexpr auto invalid="Invalid or incomplete ZIP. Copy the whole pack again.";
constexpr auto unsupported="Use a stored ZIP under 4 GB without encryption or ZIP64.";

U32 u16(const Byte* p) {return U32(p[0])|(U32(p[1])<<8);}
U32 u32(const Byte* p) {return u16(p)|(u16(p+2)<<16);}
std::string fold(std::string s) {
    for(auto& c:s)if(c>='A' && c<='Z')c=static_cast<char>(c-'A'+'a');
    return s;
}

std::unique_ptr<std::istream> openZip(const GameFile& file,U64& length) {
    auto in=file.open?file.open():nullptr;
    if(!in || !in->seekg(0,std::ios::end))
        throw std::runtime_error("ZIP unavailable. Reconnect and rescan.");
    const std::streamoff end=in->tellg();
    if(end<22)throw std::runtime_error(invalid);
    length=static_cast<U64>(end);
    if(length>0xffffffffu)throw std::runtime_error(unsupported);
    return in;
}

struct Entry {
    U64 offset;
    U32 size,crc;
};

// Only a bounded amount of small-file traffic is spent on CRC per open.
// Large BIFs and ERFs must stay random-access, even on removable storage.
void checkCrc(std::istream& in,Entry entry) {
    if(entry.size>4*MiB)return;
    static const auto table=[] {
        std::array<U32,256> values{};
        for(U32 i=0;i<256;++i) {
            U32 v=i;
            for(int j=0;j<8;++j)v=(v>>1)^((v&1)?0xedb88320u:0u);
            values[i]=v;
        }
        return values;
    }();
    U32 crc=0xffffffffu;
    std::array<char,16384> data;
    in.seekg(static_cast<std::streamoff>(entry.offset),std::ios::beg);
    for(U32 left=entry.size;left;) {
        const auto n=(std::min)(left,static_cast<U32>(data.size()));
        if(!in.read(data.data(),n))throw std::runtime_error(invalid);
        for(U32 i=0;i<n;++i)crc=(crc>>8)^table[(crc^static_cast<Byte>(data[i]))&255];
        left-=n;
    }
    if((crc^0xffffffffu)!=entry.crc)throw std::runtime_error("ZIP CRC mismatch. Recopy the pack.");
}

class EntryBuffer final:public std::streambuf {
    std::unique_ptr<std::istream> in_;
    std::streamoff base_,size_,pos_{};
protected:
    pos_type seekoff(off_type offset,std::ios_base::seekdir dir,std::ios_base::openmode mode) override {
        if(!(mode&std::ios::in) || (mode&std::ios::out))return pos_type(-1);
        const auto start=dir==std::ios::beg?0:dir==std::ios::end?size_:pos_;
        if(offset < -start || offset > size_-start)return pos_type(-1);
        pos_=start+offset;
        return pos_type(pos_);
    }
    pos_type seekpos(pos_type pos,std::ios_base::openmode mode) override {
        return seekoff(static_cast<off_type>(pos),std::ios::beg,mode);
    }
    std::streamsize xsgetn(char* dest,std::streamsize n) override {
        if(n<=0 || pos_==size_)return 0;
        n=(std::min)(n,static_cast<std::streamsize>(size_-pos_));
        if(!in_->seekg(base_+pos_,std::ios::beg).read(dest,n))
            throw std::runtime_error("Cannot read ZIP. Reconnect and rescan.");
        pos_+=n;
        return n;
    }
    int_type uflow() override {
        char c;
        return xsgetn(&c,1)?traits_type::to_int_type(c):traits_type::eof();
    }
    int_type underflow() override {
        const auto value=uflow();
        if(value!=traits_type::eof())--pos_;
        return value;
    }
    std::streamsize showmanyc() override {return static_cast<std::streamsize>(size_-pos_);}
public:
    EntryBuffer(const GameFile& source,U64 expected,Entry entry)
        :base_(static_cast<std::streamoff>(entry.offset)),size_(entry.size) {
        U64 length{};
        in_=openZip(source,length);
        if(length!=expected)throw std::runtime_error("ZIP changed. Rescan the folder.");
        checkCrc(*in_,entry);
    }
};

class EntryStream final:public std::istream {
    EntryBuffer buffer_;
public:
    EntryStream(const GameFile& source,U64 length,Entry entry)
        :std::istream(nullptr),buffer_(source,length,entry) {rdbuf(&buffer_);}
};

Bytes readAt(std::istream& in,U64 offset,U32 count) {
    Bytes bytes(count);
    if(count && !in.seekg(static_cast<std::streamoff>(offset),std::ios::beg)
         .read(reinterpret_cast<char*>(bytes.data()),count))
        throw std::runtime_error(invalid);
    return bytes;
}

void checkExtra(const Byte* p,U32 n) {
    while(n) {
        if(n<4 || u16(p+2)>n-4)throw std::runtime_error(invalid);
        if(u16(p)==1)throw std::runtime_error(unsupported); // ZIP64
        const auto step=4+u16(p+2);
        n-=step;
        p+=step;
    }
}

// Reject absolute paths, drive/stream names and ambiguous dot components
// before dropping any game prefix or ignoring unsupported file types.
fs::path label(std::string name,unsigned game) {
    std::replace(name.begin(),name.end(),'\\','/');
    for(unsigned char c:name)
        if(c<32 || c>126 || c==':')throw std::runtime_error("Unsafe ZIP filename.");
    for(std::size_t at=0;at<name.size();) {
        const auto slash=name.find('/',at);
        const auto part=name.substr(at,slash-at);
        if(part.empty() || part.back()=='.' || part.back()==' ')
            throw std::runtime_error("Unsafe ZIP path.");
        if(slash==std::string::npos)break;
        at=slash+1;
    }
    if(name.back()=='/')return {};
    const auto prefix=fold(name.substr(0,7));
    if(prefix=="kotor1/" || prefix=="kotor2/") {
        if(prefix[5]!=(game==1?'1':'2'))return {};
        name.erase(0,7);
    }
    const fs::path path(name);
    if(path.has_parent_path() && !gameSubfolder(path.parent_path()))return {};
    if(fold(path.extension().u8string())==".zip" || !supportedFile(path.filename()))return {};
    return path;
}

struct Directory {U64 start; U32 size,count;};
Directory directory(std::istream& in,U64 length) {
    // The last record can be followed only by its 16-bit-length comment.
    auto tail=readAt(in,length-22,22);
    if(u32(tail.data())!=0x06054b50 || u16(tail.data()+20)) {
        const auto n=static_cast<U32>((std::min<U64>)(length,65535+22));
        tail=readAt(in,length-n,n);
    }
    for(std::size_t i=tail.size()-21;i>0;--i) {
        const auto* end=tail.data()+i-1;
        if(u32(end)!=0x06054b50 || u16(end+20)!=tail.size()-i-21)continue;
        Directory dir{u32(end+16),u32(end+12),u16(end+10)};
        if(u32(end+4) || u16(end+8)!=dir.count || dir.count>maxFiles ||
           dir.size>16*MiB || dir.start==0xffffffffu)
            throw std::runtime_error(unsupported);
        if(dir.start+dir.size!=length-tail.size()+i-1 || dir.size<46*dir.count)
            throw std::runtime_error(invalid);
        return dir;
    }
    throw std::runtime_error(invalid);
}

// The central directory is authoritative. Check the local header and any
// following data descriptor before allowing access to the payload.
Entry localEntry(std::istream& in,const Byte* central,U64 limit,U64& end) {
    const U64 start=u32(central+42);
    const U32 flags=u16(central+8),nameLen=u16(central+28);
    Entry entry{0,u32(central+24),u32(central+16)};
    if(start+30>limit)throw std::runtime_error(invalid);
    auto h=readAt(in,start,30);
    const U32 extra=u16(h.data()+28);
    entry.offset=start+30+nameLen+extra;
    end=entry.offset+entry.size;
    if(u32(h.data())!=0x04034b50 || u16(h.data()+6)!=flags || u16(h.data()+8) ||
       u16(h.data()+26)!=nameLen || extra>4096 || end>limit)
        throw std::runtime_error(invalid);
    const auto variable=readAt(in,start+30,nameLen+extra);
    if(std::memcmp(variable.data(),central+46,nameLen))throw std::runtime_error(invalid);
    checkExtra(variable.data()+nameLen,extra);
    for(unsigned i=0;i<3;++i) {
        const auto v=u32(h.data()+14+4*i);
        if(v!=u32(central+16+4*i) && (!(flags&8) || v))throw std::runtime_error(invalid);
    }
    if(flags&8) {
        if(end+12>limit)throw std::runtime_error(invalid);
        auto desc=readAt(in,end,12);
        if(u32(desc.data())==0x08074b50 && std::memcmp(desc.data(),central+16,12)) {
            end+=4;
            if(end+12>limit)throw std::runtime_error(invalid);
            desc=readAt(in,end,12);
        }
        if(std::memcmp(desc.data(),central+16,12))throw std::runtime_error(invalid);
        end+=12;
    }
    return entry;
}

std::vector<GameFile> inspect(const GameFile& zip,unsigned game,std::size_t& budget) {
    U64 length{};
    auto in=openZip(zip,length);
    const auto dir=directory(*in,length);
    if(dir.count>budget)throw std::runtime_error("Too many ZIP entries.");
    budget-=dir.count;
    const auto data=readAt(*in,dir.start,dir.size);
    const auto source=std::make_shared<const GameFile>(zip);
    std::vector<GameFile> files;
    std::vector<std::pair<U64,U64>> ranges;
    std::set<std::string> seen;
    std::size_t pos=0;
    for(U32 i=0;i<dir.count;++i) {
        if(data.size()-pos<46)throw std::runtime_error(invalid);
        const auto* row=data.data()+pos;
        const auto nameLen=u16(row+28),extra=u16(row+30);
        pos+=46+nameLen+extra+u16(row+32);
        if(u32(row)!=0x02014b50 || pos>data.size() || !nameLen || nameLen>256 ||
           extra>4096)
            throw std::runtime_error(invalid);
        if((u16(row+8)&~0x0808u) || u16(row+10) || u16(row+34) ||
           u32(row+24)==0xffffffffu || u32(row+42)==0xffffffffu ||
           (u16(row+40)&0xf000)==0xa000)
            throw std::runtime_error(unsupported);
        if(u32(row+20)!=u32(row+24))throw std::runtime_error(invalid);
        checkExtra(row+46+nameLen,extra);
        const auto path=label(std::string(reinterpret_cast<const char*>(row+46),nameLen),game);
        U64 end{};
        const auto entry=localEntry(*in,row,dir.start,end);
        ranges.emplace_back(u32(row+42),end);
        if(path.empty())continue;
        if(!seen.insert(fold(path.generic_u8string())).second)
            throw std::runtime_error("Duplicate file in ZIP.");
        files.push_back({path,[source,length,entry]{
            return std::make_unique<EntryStream>(*source,length,entry);
        }});
    }
    if(pos!=data.size())throw std::runtime_error(invalid);
    std::sort(ranges.begin(),ranges.end());
    for(std::size_t i=1;i<ranges.size();++i)
        if(ranges[i].first<ranges[i-1].second)throw std::runtime_error(invalid);
    if(files.empty())throw std::runtime_error("No matching KOTOR game files in ZIP.");
    return files;
}
}

void appendRoomZips(GameFiles& catalog,unsigned game) {
    if(game!=1 && game!=2)throw std::runtime_error("Choose KOTOR1 or KOTOR2.");
    const auto original=catalog.files.size();
    if(original>maxFiles)throw std::runtime_error("Too many game files.");
    std::set<std::string> present;
    std::vector<std::size_t> packs;
    for(std::size_t i=0;i<original;++i) {
        const auto& path=catalog.files[i].path;
        if(fold(path.extension().u8string())==".zip") {
            if(!path.has_parent_path() || fold(path.parent_path().u8string())=="rooms")
                packs.push_back(i);
        } else if(supportedFile(path.filename()))present.insert(fold(path.generic_u8string()));
    }
    std::string error;
    std::size_t budget=maxFiles,attempts=0;
    for(const auto index:packs) {
        if(++attempts>32) {error="Too many ZIP packs.";break;}
        try {
            // A malformed pack contributes nothing. Other packs and physical
            // files remain usable, with loose files taking precedence.
            auto entries=inspect(catalog.files[index],game,budget);
            if(entries.size()>maxFiles-catalog.files.size())
                throw std::runtime_error("Too many game files in ZIP.");
            for(auto& file:entries)
                if(present.insert(fold(file.path.generic_u8string())).second)
                    catalog.files.push_back(std::move(file));
        } catch(const std::runtime_error& e) {
            if(error.empty())error=e.what();
        }
    }
    if(!error.empty()) {
        if(present.empty())throw std::runtime_error(error);
        catalog.roomHint=error;
    }
}
}
