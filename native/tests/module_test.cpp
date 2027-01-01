// Purely synthetic archives. No resources from the game are embedded.
#include "../core/module.hpp"
#include <array>
#include <fstream>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <utility>

namespace {
using Bytes = std::vector<std::uint8_t>;
using Word = std::uint32_t;
void require(bool ok) {
    if (!ok) throw std::runtime_error("Unexpected module result");
}
template<class F> void rejected(F test) {
    try { test(); }
    catch (const std::runtime_error&) { return; }
    throw std::runtime_error("Expected rejection of invalid module");
}
void put(Bytes& b, std::size_t at, Word value) {
    for (unsigned i=0; i<4; ++i) b.at(at+i) = static_cast<std::uint8_t>(value >> (8*i));
}
void add(Bytes& b, Word v) {
    b.resize(b.size()+4);
    put(b,b.size()-4,v);
}
Word length(const Bytes& b) { return static_cast<Word>(b.size()); }
void name(Bytes& b, const std::string& text, std::size_t width) {
    require(text.size()<=width);
    const auto end = b.size()+width;
    b.insert(b.end(),text.begin(),text.end());
    b.resize(end);
}
struct Field { std::string label; Word type, value; };
struct Gff {
    Bytes rows, fields, labels, data, indices, lists;
    void row(Word kind, std::initializer_list<Field> members) {
        add(rows,kind);
        add(rows,members.size()==1 ? length(fields)/12 : length(indices));
        add(rows,static_cast<Word>(members.size()));
        for (const auto& f : members) {
            if (members.size()!=1) add(indices,length(fields)/12);
            add(fields,f.type); add(fields,length(labels)/16); add(fields,f.value);
            name(labels,f.label,16);
        }
    }
    Field list(std::string label,std::initializer_list<Word> children) {
        const auto start = length(lists);
        add(lists,static_cast<Word>(children.size()));
        for (Word i : children) add(lists,i);
        return {label,15,start};
    }
    Field ref(std::string label,std::string value, Word type=11) {
        const auto start = length(data);
        if (type==11) data.push_back(static_cast<std::uint8_t>(value.size()));
        else add(data,static_cast<Word>(value.size()));
        name(data,value,value.size());
        return {label,type,start};
    }
    Field loc(std::string label, Word entry) {
        const auto start = length(data);
        add(data,8); add(data,entry); add(data,0);
        return {label,12,start};
    }
    Bytes build(const std::string& type) const {
        Bytes b;
        name(b,type+" V3.2",8);
        b.resize(56);
        std::size_t pos=8;
        for (auto part : {&rows,&fields,&labels,&data,&indices,&lists}) {
            put(b,pos,length(b));
            put(b,pos+4,length(*part)/(pos==24 ? 16u : pos<24 ? 12u : 1u));
            b.insert(b.end(),part->begin(),part->end());
            pos+=8;
        }
        return b;
    }
};
struct Entry { std::string ref; Word type; Bytes payload; };
Bytes rim(std::initializer_list<Entry> entries) {
    Bytes b;
    name(b,"RIM V1.0",8);
    b.resize(120);
    put(b,12,static_cast<Word>(entries.size())); put(b,16,120);
    auto start = static_cast<Word>(120+32*entries.size());
    Word id=0;
    for (const auto& e : entries) {
        name(b,e.ref,16); add(b,e.type); add(b,id++);
        add(b,start); add(b,length(e.payload));
        start+=length(e.payload);
    }
    for (const auto& e : entries) b.insert(b.end(),e.payload.begin(),e.payload.end());
    return b;
}
} // namespace

void test_module(const std::filesystem::path& temp) {
    constexpr Word root=0xffffffffu;
    Gff info,area,git,utc;
    info.row(root,{info.list("Mod_Area_list",{1}),info.ref("Mod_Entry_Area","TEST"),
                   {"Mod_Entry_X",8,0x3f800000u}});
    info.row(6,{info.ref("Area_Name","test")}); // one field, inline index
    area.row(root,{area.loc("Name",99),area.ref("Tag","Start",10),area.list("Rooms",{1})});
    area.row(0,{area.ref("RoomName","Hall",10)});
    git.row(root,{{"UseTemplates",0,1},git.list("Creature List",{1,2,3}),
                  git.list("Door List",{4}),git.list("Placeable List",{})});
    git.row(4,{git.ref("TemplateResRef","Bot"),{"XPosition",8,0xc0200000u},
               {"YOrientation",8,0x3f800000u}});
    git.row(4,{git.ref("TemplateResRef","bot")});
    git.row(1,{}); // ignored by the PC creature loader
    git.row(8,{});
    utc.row(root,{utc.ref("TemplateResRef","bot"),utc.ref("Tag","Guard",10),
                  {"Appearance_Type",2,0x1002a},utc.loc("FirstName",100)});

    auto map = [&] {
        return rim({{"module",2014,info.build("IFO")},{"test",2012,area.build("ARE")},
                    {"TEST",2023,git.build("GIT")}});
    };
    auto templates = [&] { return rim({{"BOT",2027,utc.build("UTC")}}); };
    const auto base=map(), actors=templates();
    {
        namespace fs=std::filesystem;
        const auto folder=temp/"mixed",nested=folder/"modules";
        fs::create_directories(nested);
        auto write=[](const fs::path& path,const Bytes& b){
            std::ofstream f(path,std::ios::binary);
            f.write(reinterpret_cast<const char*>(b.data()),static_cast<std::streamsize>(b.size()));
            f.close();
            require(bool(f));
        };
        write(nested/"end_m01aa.rim",base);
        write(nested/"end_m01aa_s.rim",actors);
        write(folder/"end_m01ab.rim",base);
        write(folder/"END_M01AB_S.RIM",rim({{"k_pend_carth11",2010,Bytes{7}}}));
        require(k1::load_module(folder).has("k_pend_carth11",2010));
        fs::rename(nested/"end_m01aa.rim",folder/"end_m01aa.rim");
        fs::rename(nested/"end_m01aa_s.rim",folder/"end_m01aa_s.rim");
        require(k1::load_module(folder).has("k_pend_carth11",2010));
        // A nested pair takes precedence, even if it lacks this script.
        write(nested/"end_m01ab.rim",base);
        write(nested/"end_m01ab_s.rim",actors);
        require(!k1::load_module(folder).has("k_pend_carth11",2010));
    }
    const auto m=k1::parse_module(base,actors);
    require(m.area=="test" && m.tag=="Start" && m.entry.x==1 && !m.entry.y);
    require(m.name_ref==99 && m.on_enter.empty() && m.rooms.size()==1 && m.rooms[0]=="hall");
    require(m.doors==1 && !m.placeables && m.creatures.size()==2);
    const auto& first=m.creatures.front();
    require(first.resref=="bot" && first.appearance==42 && first.name_ref==100 && first.tag=="Guard");
    require(first.pose.x==-2.5f && first.pose.dir_y==1 && m.creatures[1].pose.x==0);
    rejected([&]{ k1::parse_module(base,rim({})); });
    rejected([&]{ k1::load_module({}, "../other"); });
    for (std::size_t i=0; i<base.size(); ++i) {
        rejected([&]{ k1::parse_module(Bytes(base.begin(),base.begin()+i),actors); });
    }
    for (std::size_t at : {12,16,144,148}) {
        auto broken=base;
        put(broken,at,0xffffffffu);
        rejected([&]{ k1::parse_module(broken,actors); });
    }
    auto bad = [&](Bytes& section,std::size_t at,Word value) {
        const auto saved=section;
        put(section,at,value);
        rejected([&]{ k1::parse_module(map(),templates()); });
        section=saved;
    };
    bad(info.lists,4,0xffffffffu);  // invalid area row
    bad(info.indices,0,99999);      // invalid field
    bad(area.fields,4,99999);       // invalid label
    bad(area.data,0,0xffffffffu);   // localized string size
    bad(git.lists,0,0xffffffffu);   // invalid list length
    bad(git.fields,8,0);            // unsupported embedded save data
    bad(git.fields,5*12+8,0x7fc00000u); // NaN position
    bad(utc.fields,2*12,4);         // appearance must be a WORD
    utc.data.at(1)='x';
    rejected([&]{ k1::parse_module(base,templates()); });
}
