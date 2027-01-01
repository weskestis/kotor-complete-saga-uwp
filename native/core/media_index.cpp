// SPDX-License-Identifier: GPL-3.0-or-later
#include "media_index.hpp"
#include <fstream>
namespace k1 {
namespace {
namespace fs=std::filesystem;
std::string lower(std::string s){for(auto& c:s)if(c>='A'&&c<='Z')c=static_cast<char>(c+32);return s;}
fs::path find(const std::map<std::string,fs::path>& table,std::string name) {
    auto p=table.find(lower(std::move(name)));
    return p==table.end()?fs::path{}:p->second;
}
std::vector<std::string> tracks(const Resources& db,const std::string& name) {
    auto table=db.table(name);
    std::vector<std::string> list;
    for(std::size_t i=0;i<table.rows();++i)list.push_back(lower(table.get(i,"resource")));
    return list;
}
}
MediaIndex::MediaIndex(const Resources& db)
    :music_(tracks(db,"ambientmusic")),ambient_(tracks(db,"ambientsound")) {
    for(auto& root:fs::directory_iterator(db.root())) {
        if(!fs::is_directory(root.symlink_status()))continue;
        auto dir=lower(root.path().filename().string());
        Table* table=dir=="streamwaves"?&voices_:dir=="streammusic"?&songs_:dir=="movies"?&movies_:dir=="streamsounds"?&sounds_:nullptr;
        if(!table)continue;
        for(auto& entry:fs::recursive_directory_iterator(root)){
            if(!fs::is_regular_file(entry.symlink_status()))continue;
            auto ext=lower(entry.path().extension().string());
            if(ext!=(table==&movies_?".bik":".wav"))continue;
            if(table->size()>=60000)throw std::runtime_error("PC media index exceeds limit");
            table->emplace(lower(entry.path().stem().string()),entry.path());
        }
    }
}
fs::path MediaIndex::movie(std::string ref) const {
    auto file=find(movies_,ref);
    if(file.empty()&&ref=="5_9")file=find(movies_,"05_9");
    if(file.empty()&&ref=="05_1")file=find(movies_,"05_1c");
    if(file.empty()&&ref=="57")file=find(movies_,"56b");
    return file;
}
fs::path MediaIndex::speech(std::string ref) const {
    return find(voices_,std::move(ref));
}
fs::path MediaIndex::music(std::string ref) const {return find(songs_,std::move(ref));}
fs::path MediaIndex::music(int n,bool ambient) const {
    const auto& list=ambient?ambient_:music_;
    if(n<0||static_cast<std::size_t>(n)>=list.size())return {};
    return find(songs_,list[n]);
}
std::vector<std::uint8_t> MediaIndex::sound(const Resources& db,std::string ref) const {
    auto path=find(sounds_,ref);
    if(path.empty())return db.has(ref,4)?db.read(ref,4):std::vector<std::uint8_t>{};
    std::ifstream stream(path,std::ios::binary|std::ios::ate);
    auto len=static_cast<std::streamoff>(stream.tellg());
    if(len<=0||len>64*1024*1024)throw std::runtime_error("Invalid PC sound size");
    std::vector<std::uint8_t> data(static_cast<std::size_t>(len));
    stream.seekg(0);
    if(!stream.read(reinterpret_cast<char*>(data.data()),len))throw std::runtime_error("PC sound read failed");
    return data;
}
}
