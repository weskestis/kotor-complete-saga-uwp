// SPDX-License-Identifier: GPL-3.0-or-later
#include "StoryData.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <sstream>
#include <stdexcept>

namespace saga {
namespace {
using std::string;
using Fields=std::vector<string>;

void require(bool ok) {
    if(!ok)throw std::runtime_error("Invalid campaign data. Recopy the complete game pack.");
}
string lower(string s) {
    for(char& c:s)if(c>='A' && c<='Z')c=static_cast<char>(c-'A'+'a');
    return s;
}
Fields split(const string& s,char delimiter,std::size_t limit) {
    Fields result;
    for(std::size_t start=0;;) {
        require(result.size()<limit);
        auto end=s.find(delimiter,start);
        result.push_back(s.substr(start,end-start));
        if(end==string::npos)return result;
        start=end+1;
    }
}
string token(const string& s,bool optional=false) {
    require((optional || !s.empty()) && s.size()<=64 &&
            s.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_")==string::npos);
    return s;
}
int number(const string& s,int lo=0,int hi=65535) {
    int value=0;
    auto parsed=std::from_chars(s.data(),s.data()+s.size(),value);
    require(parsed.ec==std::errc{} && parsed.ptr==s.data()+s.size() &&
            value>=lo && value<=hi);
    return value;
}
float coord(const string& s) {
    float value=0;
    auto parsed=std::from_chars(s.data(),s.data()+s.size(),value);
    require(parsed.ec==std::errc{} && parsed.ptr==s.data()+s.size() &&
            std::isfinite(value) && std::abs(value)<=100000.f);
    return value;
}
void replaceAll(string& s,const string& what,const string& replacement) {
    std::size_t pos=0;
    while((pos=s.find(what,pos))!=string::npos) {
        s.replace(pos,what.size(),replacement);
        pos+=replacement.size();
    }
}

// Each dialogue entry has a list of player responses. Every response may
// lead to different entries depending on the first matching predicate.
// Only this explicit subset is supported. Script labels are inert data.
void addChoice(StoryData& data,const Fields& f) {
    require(f.size()==7);
    const auto it=data.dialogues.find(f[1]);
    require(it!=data.dialogues.end());
    const auto node=it->second.find(number(f[2]));
    require(node!=it->second.end() && node->second.choices.size()<16);
    StoryChoice choice;
    choice.visibility=f[3];
    require(f[3].empty() || f[3]=="unshielded" || f[3]=="unassigned");
    choice.script=token(f[4],true);
    choice.text=f[6].empty()?"Continue":f[6];
    for(const auto& link:split(f[5],',',8)) {
        auto pair=split(link,':',2);
        require(pair.size()==2);
        const string& predicate=pair[0];
        require(predicate=="*" || predicate=="k_con_issoldier" || predicate=="k_con_isscout" ||
                predicate=="k_con_com42" || predicate=="k_con_com32" ||
                predicate=="k_con_comhack" || predicate=="patrol");
        require(choice.branches.empty() || choice.branches.back().first!="*");
        choice.branches.emplace_back(predicate,number(pair[1],-1));
    }
    require(choice.branches.back().first=="*");
    choice.next=choice.branches.back().second;
    node->second.choices.push_back(std::move(choice));
}
void addRecord(StoryData& data,const Fields& f) {
    if(f[0]=="O") {
        require(f.size()==17 && data.objects.size()<8192);
        StoryObject obj;
        obj.id=token(f[1]);
        obj.kind=token(f[2]);
        require(f[3].size()<=64);
        obj.tag=f[3]; // Original tags can contain spaces.
        obj.resref=token(f[4]);
        obj.name=f[5];
        obj.model=token(f[6],true);
        obj.dialogue=token(f[7],true);
        obj.destination=token(f[8],true);
        obj.pos={coord(f[9]),coord(f[10]),coord(f[11])};
        obj.yaw=coord(f[12]);
        obj.hp=number(f[13]);
        obj.appearance=number(f[14]);
        obj.locked=number(f[15],0,1)!=0;
        obj.script=token(f[16],true);
        require(data.objects.emplace(f[1],std::move(obj)).second);
    } else if(f[0]=="I" || f[0]=="P") {
        require(f.size()==(f[0]=="I"?4u:5u));
        auto it=data.objects.find(f[1]);
        require(it!=data.objects.end());
        auto& obj=it->second;
        if(f[0]=="I") {
            require(obj.loot.size()<128 && obj.loot.emplace(token(f[2]),number(f[3],1)).second);
        } else {
            require(obj.kind=="trigger" && obj.polygon.size()<128);
            obj.polygon.push_back({coord(f[2]),coord(f[3]),coord(f[4])});
        }
    } else if(f[0]=="T") {
        require(f.size()==3 && !f[2].empty() && data.items.emplace(token(f[1]),f[2]).second);
    } else if(f[0]=="D") {
        require(f.size()==7 && !f[3].empty() && !f[6].empty());
        StoryLine line;
        line.speaker=f[3];
        line.voice=token(f[4],true);
        line.script=token(f[5],true);
        line.text=f[6];
        require(data.dialogues[token(f[1])].emplace(number(f[2]),std::move(line)).second);
    } else if(f[0]=="R") {
        addChoice(data,f);
    } else require(false);
}
StoryData parse(const string& bytes) {
    StoryData data;
    std::istringstream input(bytes);
    string s;
    bool done=false;
    unsigned count=0;
    while(std::getline(input,s)) {
        require(!done && ++count<=32768 && s.size()<=4096);
        if(!s.empty() && s.back()=='\r')s.pop_back();
        for(unsigned char ch:s)require(ch=='\t' || (ch>=32 && ch<127));
        if(count==1)require(s=="K1S1");
        else if(s=="END")done=true;
        else addRecord(data,split(s,'\t',17));
    }
    require(done && !data.dialogues.empty() && !data.objects.empty());
    for(const auto& obj:data.objects)
        for(const auto& loot:obj.second.loot)require(data.items.count(loot.first)!=0);
    for(const auto& graph:data.dialogues)
        for(const auto& node:graph.second)
            for(const auto& choice:node.second.choices)
                for(const auto& link:choice.branches)
                    require(link.second==-1 || graph.second.count(link.second)!=0);
    return data;
}
}

StoryData loadStoryData(const GameFiles& files) {
    const GameFile* source=nullptr;
    for(const auto& file:files.files) {
        if(lower(file.path.generic_u8string())!="data/campaign.k1s")continue;
        if(source)throw std::runtime_error("Multiple campaign packs found. Keep only one.");
        source=&file;
    }
    if(!source)return {};
    auto in=source->open?source->open():nullptr;
    require(in && in->seekg(0,std::ios::end));
    const std::streamoff length=in->tellg();
    require(length>0 && length<=4*1024*1024);
    string bytes(static_cast<std::size_t>(length),'\0');
    require(static_cast<bool>(in->seekg(0).read(bytes.data(),static_cast<std::streamsize>(length))));
    return parse(bytes);
}

StoryLine StoryData::line(const string& conversation,int index,const string& profession,
                          int parts,int spikes,bool shields,bool patrol,const string& playerName) const {
    const auto tree=dialogues.find(conversation);
    if(tree==dialogues.end() || !tree->second.count(index))
        throw std::runtime_error("Missing dialogue. Check your campaign pack version.");
    StoryLine page=tree->second.at(index);
    const auto job=lower(profession);
    const auto expand=[&](string& s) {
        replaceAll(s,"<CUSTOM42> repair part(s)","2 repair parts");
        replaceAll(s,"<CUSTOM32> spike(s)","2 spikes");
        // A character without an assigned name skips the optional introduction.
        if(playerName.empty())replaceAll(s," I'm <FullName>, by the way.","");
        replaceAll(s,"<FullName>",playerName.empty()?"the survivor":playerName.substr(0,28));
    };
    expand(page.text);
    auto& list=page.choices;
    list.erase(std::remove_if(list.begin(),list.end(),[&](const StoryChoice& choice) {
        return (shields && choice.visibility=="unshielded") ||
               (patrol && choice.visibility=="unassigned");
    }),list.end());
    for(auto& choice:list) {
        expand(choice.text);
        for(const auto& branch:choice.branches) {
            const auto& key=branch.first;
            if(key=="*" || (key=="k_con_issoldier" && job=="soldier") ||
               (key=="k_con_isscout" && job=="scout") ||
               (key=="k_con_com42" && parts>=2) || (key=="k_con_com32" && spikes>=2) ||
               (key=="k_con_comhack" && spikes>=1) || (key=="patrol" && patrol)) {
                choice.next=branch.second;
                break;
            }
        }
    }
    return page;
}
}
