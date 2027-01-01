// SPDX-License-Identifier: GPL-3.0-or-later
#include "profile.hpp"
#include <algorithm>
#include <fstream>

namespace k1 {
namespace {
namespace fs=std::filesystem;
std::string canonical(std::string ref){
    for(auto& c:ref)if(c>='A'&&c<='Z')c=char(c+32);
    if(ref=="05_1")return "05_1c";
    if(ref=="57")return "56b";
    if(ref=="5_9")return "05_9";
    return ref;
}
int maximum(int n){
    if(n<Profile::Turn)return 10;
    if(n<Profile::Invert)return 20;
    if(n==Profile::Resolution)return 3;
    return n==Profile::Challenge||n==Profile::SafeArea?2:1;
}
int minimum(int n){return n==Profile::Turn||n==Profile::Tilt?2:0;}
}
void Profile::adjust(Option n,int direction){
    if(!direction)return;
    auto& v=levels.at(n);
    v=maximum(n)==1?!v:std::clamp(v+(direction>0?1:-1),minimum(n),maximum(n));
}
void Profile::defaults(){levels=Profile{}.levels;}
void Profile::load(const fs::path& path){
    std::error_code ec;
    if(!fs::is_regular_file(fs::symlink_status(path,ec))||ec||fs::file_size(path,ec)>16384||ec)return;
    std::ifstream f(path);
    std::string tag;
    if(!(f>>tag))return;
    const int count=tag=="K1PROFILE1"?Challenge:tag=="K1PROFILE2"?Resolution:
                    tag=="K1PROFILE3"?AspectRatio:tag=="K1PROFILE4"?Count:0;
    if(!count)return;
    auto settings=Profile{}.levels;
    for(int i=0;i<count;++i)
        if(!(f>>settings[i])||settings[i]<minimum(i)||settings[i]>maximum(i))return;
    // Version 3 had no 720p entry. Keep the original display mode and
    // never consume numeric movie IDs as newly appended preferences.
    if(count==AspectRatio){
        if(settings[Resolution]>2)return;
        ++settings[Resolution];
    }
    std::set<std::string> unlocked;
    while(f>>tag){
        if(tag.size()>16||tag.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-")!=tag.npos||
           unlocked.size()>=512)return;
        unlocked.insert(tag);
    }
    if(!f.eof())return;
    seen=std::move(unlocked);levels=settings;
    for(auto& m:movies)if(seen.count(m.ref))m.available=true;
}
bool Profile::save(const fs::path& path) const {
    auto tmp=path;tmp+=".tmp";
    std::error_code ec;
    if(fs::exists(tmp,ec)){
        if(!fs::is_regular_file(fs::symlink_status(tmp,ec))||ec||!fs::remove(tmp,ec))return false;
    }
    if(ec||fs::is_symlink(fs::symlink_status(tmp,ec)))return false;
    std::ofstream f(tmp,std::ios::trunc);
    f<<"K1PROFILE4\n";
    for(auto x:levels)f<<x<<" ";
    f<<"\n";
    for(auto& ref:seen)f<<ref<<"\n";
    f.close();
    if(!f)return false;
    fs::rename(tmp,path,ec);
    return !ec;
}
void Profile::catalog(const Resources& db,const MediaIndex& media){
    movies.clear();
    if(!db.has("movies",2017))return;
    auto table=db.table("movies");
    for(std::size_t i=0;i<table.rows()&&movies.size()<512;++i){
        int order=table.integer(i,"order"),name=table.integer(i,"strrefname");
        if(order<0||name<0)continue;
        auto ref=canonical(table.label(i));
        if(ref.empty()||ref.size()>16||ref.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-")!=ref.npos||
           media.movie(ref).empty())continue;
        int desc=table.integer(i,"strrefdesc");
        movies.push_back({ref,db.text(name),desc>=0?db.text(desc):"",order,
                          table.integer(i,"alwaysshow",0)==1||seen.count(ref)>0});
    }
    std::stable_sort(movies.begin(),movies.end(),[](const MovieEntry& a,const MovieEntry& b){return a.order<b.order;});
}
bool Profile::unlock(std::string ref){
    ref=canonical(std::move(ref));
    for(auto& m:movies)if(m.ref==ref&&!m.available){
        m.available=true;
        return seen.insert(ref).second;
    }
    return false;
}
}
