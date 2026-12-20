// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "k1_save_backup.hpp"
#include <chrono>
#include <cstdio>
#include <ostream>

namespace k1save {
// Read only the five stored entries emitted by snapshot, in their known order.
// No path read from a ZIP is ever used as a filesystem destination.
inline bool stageSlot(const fs::path& archive,const fs::path& stage,const fs::path& slot,
                      const std::array<Part,5>& parts,const std::array<bool,5>& present) {
    struct Reader {
        unzFile handle;
        ~Reader() { if(handle)unzClose(handle); }
    } reader{unzOpen(archive.string().c_str())};
    unzFile zip=reader.handle;
    unz_global_info64 header{};
    if(!zip || unzGetGlobalInfo64(zip,&header)!=UNZ_OK || header.number_entry!=parts.size() ||
       unzGoToFirstFile(zip)!=UNZ_OK)return false;
    Size total=0;
    for(std::size_t i=0;i<parts.size();++i) {
        if(i && unzGoToNextFile(zip)!=UNZ_OK)return false;
        const auto& item=parts[i];
        const auto expected=slot.filename().string()+"/"+item.name;
        unz_file_info64 entry{};
        char name[96]{};
        if(unzGetCurrentFileInfo64(zip,&entry,name,sizeof(name),nullptr,0,nullptr,0)!=UNZ_OK ||
           entry.size_filename!=expected.size() || std::memcmp(name,expected.data(),expected.size()) ||
           entry.flag || entry.compression_method || entry.compressed_size!=entry.uncompressed_size ||
           entry.uncompressed_size>256*MiB-total)return false;
        total+=entry.uncompressed_size;
        const auto file=stage/item.name;
        std::ofstream out(file,std::ios::binary);
        std::ifstream existing;
        if(present[i])existing.open(slot/item.name,std::ios::binary);
        if(!out || (present[i] && !existing) || unzOpenCurrentFile(zip)!=UNZ_OK)return false;
        std::array<char,32768> bytes,old;
        Size copied=0;
        while(true) {
            int n=unzReadCurrentFile(zip,bytes.data(),static_cast<unsigned>(bytes.size()));
            if(n<0 || copied+static_cast<Size>(n)>entry.uncompressed_size)return false;
            if(!n)break;
            if(present[i] && (!existing.read(old.data(),n) || std::memcmp(bytes.data(),old.data(),n)))
                return false;
            if(!out.write(bytes.data(),n))return false;
            copied+=n;
        }
        out.close();
        // Closing a fully read entry checks its CRC.
        if(unzCloseCurrentFile(zip)!=UNZ_OK || !out || copied!=entry.uncompressed_size ||
           (present[i] && fs::file_size(slot/item.name)!=copied) ||
           !complete(file,item.type,copied))return false;
    }
    return true;
}

inline void recoverSlot(const fs::path& state,const fs::path& game,bool automatic,std::ostream& log) {
    const std::string kind=automatic?"AUTOSAVE":"QUICKSAVE";
    const auto slot=game/"saves"/(automatic?"000001 - AUTOSAVE":"000000 - QUICKSAVE");
    const auto backups=state/"K1-SaveBackups";
    const auto archive=backups/(kind+".zip");
    for(const auto& dir:{backups,game,slot.parent_path(),slot})
        if(!fs::is_directory(fs::symlink_status(dir)))return;
    if(!fs::is_regular_file(fs::symlink_status(archive)))return;

    const auto parts=slotParts(automatic);
    std::array<bool,5> present{};
    for(const auto& e:fs::directory_iterator(slot)) {
        if(!fs::is_regular_file(e.symlink_status()))return;
        std::size_t i=0;
        while(i<parts.size() && e.path().filename().string()!=parts[i].name)++i;
        if(i==parts.size())return; // custom files or nonstandard naming
        present[i]=true;
    }
    // Only the quicksave's fifth file is a thumbnail. The autosave's
    // pifo.ifo holds the player list and is required for a complete slot.
    // Require a matching payload or both metadata and party data.
    if((present[0] && present[1] && present[2] && present[3] && (!automatic || present[4])) ||
       (!present[3] && !(present[0] && present[2])))return;
    const auto size=fs::file_size(archive);
    if(size>257*MiB || fs::space(backups).available<size+32*MiB)return;
    const auto stage=backups/(kind+"-interrupted-"+std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    if(!fs::create_directory(stage))return;
    struct Cleanup {
        const fs::path& stage;
        const std::array<Part,5>& parts;
        bool retain=false;
        ~Cleanup() {
            if(retain)return;
            std::error_code ec;
            for(const auto& part:parts)fs::remove(stage/part.name,ec);
            fs::remove(stage,ec);
        }
    } cleanup{stage,parts};
    if(!stageSlot(archive,stage,slot,parts,present)) {
        log<<"Save recovery skipped, unmatched or invalid "<<kind<<" backup."<<std::endl;
        return;
    }
    // Each surviving file already matches the staged copy byte for byte.
    // Only publish missing files. Keep the exact pre-repair set outside saves.
    for(std::size_t i=0;i<parts.size();++i) {
        if(present[i])continue;
        const auto src=stage/parts[i].name,dest=slot/parts[i].name;
#ifdef _WIN32
        if(::_wrename(src.c_str(),dest.c_str())!=0)return;
#else
        fs::create_hard_link(src,dest);
        fs::remove(src);
#endif
    }
    cleanup.retain=true;
    log<<"Recovered "<<kind<<". Preserved interrupted files in "<<stage.filename().string()<<std::endl;
}

inline void recover(const fs::path& state,const fs::path& game,std::ostream& log) noexcept {
    for(bool automatic:{false,true}) {
        try { recoverSlot(state,game,automatic,log); }
        catch(...) {
            try { log<<"Save recovery unavailable. Continuing startup."<<std::endl; }
            catch(...) {}
        }
    }
}
}
