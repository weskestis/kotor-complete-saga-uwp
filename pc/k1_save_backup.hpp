// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>
// Boxedwine uses OF for the CPU overflow flag and undefines it after
// including unzip.h. The pinned zlib header is already guarded by then.
// Provide the prototype wrapper only for the matching minizip headers.
#pragma push_macro("OF")
#undef OF
#define OF(args) args
#if defined(_MSC_VER) || defined(K1_BUNDLED_MINIZIP)
#include "zip.h"
#include "unzip.h"
#elif __has_include(<minizip/zip.h>)
#include <minizip/zip.h>
#include <minizip/unzip.h>
#else
#include "zip.h"
#include "unzip.h"
#endif
#pragma pop_macro("OF")

// A KOTOR overwrite begins by unlinking the previous slot's individual files.
// Capture the complete slot before the first change. Never write into saves.
namespace k1save {
namespace fs=std::filesystem;
using Size=std::uint64_t;
constexpr Size MiB=1024*1024;
inline Size le32(const unsigned char* p) {
    return Size(p[0]) | Size(p[1])<<8 | Size(p[2])<<16 | Size(p[3])<<24;
}

inline bool complete(const fs::path& path, const char* type, Size size) {
    std::ifstream f(path,std::ios::binary);
    unsigned char h[56];
    if(!f.read(reinterpret_cast<char*>(h),sizeof(h)))return false;
    if(!type) { // PC quicksave thumbnail, uncompressed true color
        const auto width=h[12]+256*h[13], height=h[14]+256*h[15];
        return h[1]==0 && h[2]==2 && width && height && (h[16]==24 || h[16]==32)
            && 18+h[0]+Size(width)*height*(h[16]/8)==size;
    }
    if(std::memcmp(h,type,8)!=0)return false;
    if(type[0]=='M') { // MOD resource directory and payloads
        const Size n=le32(h+16), keys=le32(h+24), table=le32(h+28);
        if(!n || n>65536 || keys<160 || table<keys+n*24 || table+n*8>size)return false;
        f.seekg(static_cast<std::streamoff>(table));
        Size end=table+n*8;
        for(Size i=0;i<n;++i) {
            if(!f.read(reinterpret_cast<char*>(h),8) || le32(h)!=end)return false;
            end+=le32(h+4);
        }
        return end==size;
    }
    // Each GFF section must fit and reach its stated end, including list data.
    Size end=56;
    unsigned offset=8;
    for(unsigned width:{12,12,16,1,1,1}) {
        if(le32(h+offset)!=end)return false;
        end+=le32(h+offset+4)*width;
        offset+=8;
    }
    return le32(h+12)>0 && end==size;
}

inline bool writeFile(zipFile zip,const fs::path& file,const std::string& entry,Size size) {
    std::ifstream in(file,std::ios::binary);
    std::array<char,32768> bytes;
    // A null file info writes invalid month/day zero to the ZIP directory.
    zip_fileinfo info{};
    info.dosDate=0x00210000; // 1980-01-01 00:00, the DOS epoch
    if(!in || zipOpenNewFileInZip(zip,entry.c_str(),&info,nullptr,0,nullptr,0,nullptr,0,0)!=ZIP_OK)
        return false;
    while(size) {
        auto n=static_cast<unsigned>(size<bytes.size()?size:bytes.size());
        if(!in.read(bytes.data(),n) || zipWriteInFileInZip(zip,bytes.data(),n)!=ZIP_OK)return false;
        size-=n;
    }
    return in.peek()==std::char_traits<char>::eof() && zipCloseFileInZip(zip)==ZIP_OK;
}

struct Part { const char* name; const char* type; Size size{}; fs::file_time_type stamp{}; };
inline std::array<Part,5> slotParts(bool automatic) {
    return {{{"savenfo.res","NFO V3.2"},{"GLOBALVARS.res","GVT V3.2"},
             {"PARTYTABLE.res","PT  V3.2"},{"SAVEGAME.sav","MOD V1.0"},
             {automatic?"pifo.ifo":"Screen.tga",automatic?"IFO V3.2":nullptr}}};
}

inline bool snapshot(const fs::path& state,const fs::path& slot,bool automatic) {
    static std::mutex guard;
    const std::lock_guard<std::mutex> lock(guard);
    const std::string folder=automatic?"000001 - AUTOSAVE":"000000 - QUICKSAVE";
    const auto out=state/"K1-SaveBackups";
    const auto target=out/(automatic?"AUTOSAVE.zip":"QUICKSAVE.zip");
    const auto pending=out/(automatic?"AUTOSAVE.tmp":"QUICKSAVE.tmp");
    if(!fs::is_directory(fs::symlink_status(slot)) ||
       !fs::is_directory(fs::symlink_status(slot.parent_path())))return false;
    auto parts=slotParts(automatic);
    Size total=0;
    for(auto& item:parts) {
        const auto file=slot/item.name;
        if(!fs::is_regular_file(fs::symlink_status(file)))return false;
        item.size=fs::file_size(file);
        item.stamp=fs::last_write_time(file);
        if(item.size>256*MiB-total || !complete(file,item.type,item.size))return false;
        total+=item.size;
    }
    fs::create_directory(out);
    if(!fs::is_directory(fs::symlink_status(out)))return false;
    const auto tempStatus=fs::symlink_status(pending);
    if(fs::exists(tempStatus)) {
        if(!fs::is_regular_file(tempStatus))return false;
        fs::remove(pending);
    }
    // Reserve space for the game to write the next save as well.
    std::error_code ec;
    const auto space=fs::space(out,ec);
    if(!ec && space.available<2*total+32*MiB)return false;
    zipFile zip=zipOpen(pending.string().c_str(),APPEND_STATUS_CREATE);
    if(!zip)return false;
    try {
        bool ok=true;
        for(auto& item:parts)
            if(!writeFile(zip,slot/item.name,folder+"/"+item.name,item.size)) {ok=false;break;}
        const int status=zipClose(zip,nullptr);
        zip=nullptr;
        for(auto& item:parts) {
            const auto file=slot/item.name;
            if(!fs::is_regular_file(fs::symlink_status(file)) || fs::file_size(file)!=item.size ||
               fs::last_write_time(file)!=item.stamp) ok=false;
        }
        if(!ok || status!=ZIP_OK || fs::file_size(pending)<total) {
            fs::remove(pending,ec);
            return false;
        }
        fs::rename(pending,target);
        return true;
    } catch(...) {
        if(zip)zipClose(zip,nullptr);
        fs::remove(pending,ec);
        throw;
    }
}
} // namespace k1save
