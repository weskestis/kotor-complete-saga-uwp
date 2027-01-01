// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "save.hpp"
#include "campaign.hpp"
#include <algorithm>
#include <array>
#include <optional>
#include <stdexcept>

namespace k1 {
// A menu entry is derived from the save. No sidecar, migration or change
// to the wire format is required. The menu never writes a save to inspect it.
struct SaveSlots {
    static constexpr unsigned count=6;
    struct Slot {
        bool present=false,usable=false;
        std::string label;
        std::filesystem::file_time_type timestamp{};
    };
    static std::filesystem::path path(const std::filesystem::path& root,unsigned n){
        return root/(n?"Slot"+std::to_string(n)+".k1save":std::string("Autosave.k1save"));
    }
    static std::optional<std::filesystem::file_time_type> modified(const std::filesystem::path& file){
        namespace fs=std::filesystem;
        std::error_code ec;
        if(!fs::is_regular_file(fs::symlink_status(file,ec)))return {};
        const auto stamp=fs::last_write_time(file,ec);
        if(ec)return {};
        return stamp;
    }
    static bool any(const std::filesystem::path& root){
        for(unsigned i=0;i<count;++i){
            auto file=path(root,i);
            if(modified(file)||modified(save_backup(file)))return true;
        }
        return false;
    }
    // A torn primary can be newer than a good save in another slot. Rank
    // the actual loadable generation, stopping when no slot can be newer.
    std::optional<unsigned> newest(const std::shared_ptr<const Resources>& db,
                                   const std::filesystem::path& root){
        clear();
        using Time=std::filesystem::file_time_type;
        std::array<std::pair<Time,unsigned>,count> order{};
        for(unsigned i=0;i<count;++i){
            const auto file=path(root,i);
            order[i]={std::max(modified(file).value_or(Time::min()),
                               modified(save_backup(file)).value_or(Time::min())),i};
        }
        std::stable_sort(order.begin(),order.end(),[](const auto& a,const auto& b){return a.first>b.first;});
        Time best=Time::min();
        std::optional<unsigned> selected;
        for(const auto& item:order){
            if(item.first<=best)break;
            const auto& info=inspect(db,root,item.second);
            if(info.usable&&info.timestamp>best){
                selected=item.second;best=info.timestamp;
            }
        }
        return selected;
    }
    const Slot& inspect(const std::shared_ptr<const Resources>& db,
                        const std::filesystem::path& root,unsigned n){
        auto& current=rows.at(n);
        if(current)return *current;
        auto file=path(root,n);
        auto& item=current.emplace();
        std::error_code ec;
        if(!std::filesystem::is_regular_file(file,ec)&&
           !std::filesystem::is_regular_file(save_backup(file),ec)){
            item.label="Empty";return item;
        }
        item.present=true;
        try{
            auto world=Campaign::restore(db,file);
            auto* pc=world->get(Campaign::player);
            if(!pc)throw std::runtime_error("Missing player");
            const auto place=db->text(world->module.name_ref);
            item.label=pc->name+"   /   Level "+std::to_string(pc->level())+"   /   "+
                       (place.empty()?world->code:place);
            if(world->notification=="Recovered previous saved game"){
                file=save_backup(file);
                item.label+="   /   Backup";
            }
            item.timestamp=modified(file).value_or(std::filesystem::file_time_type::min());
            item.usable=true;
        }catch(const std::exception&){item.label="Unavailable   /   Check this save and its backup";}
        return item;
    }
    void clear(){rows={};}
private:
    std::array<std::optional<Slot>,count> rows{};
};
}
