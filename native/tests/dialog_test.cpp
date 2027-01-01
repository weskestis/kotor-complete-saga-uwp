// Synthetic graph tests and optional validation against a private PC install.
#include "dialog.hpp"
#include "module.hpp"
#include "resources.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void require(bool value) {
    if (!value) throw std::runtime_error("K1 dialogue check failed");
}
template<class F> void rejects(const F& test) {
    try { test(); }
    catch (const std::exception&) {return;}
    throw std::runtime_error("Invalid dialogue accepted");
}
}

void test_dialog() {
    using namespace k1;
    Dialog d;
    d.entries.resize(3); d.replies.resize(3);
    d.starts={{1,"locked"},{0,""}};
    d.entries[0].script="unlock";
    d.entries[0].links={{2,"forbidden"},{1,"open"},{0,""}};
    d.replies[1].links={{0,"forbidden"},{2,"passed"}};
    d.replies[1].script="pass";
    d.replies[0].links={{0,"",true}};
    d.on_end="done";
    d.on_abort="abort";
    bool open=false,passed=false;
    std::vector<std::string> actions;
    DialogCallbacks cb;
    cb.condition=[&](const std::string& name) {
        return (open && name=="open") || (passed && name=="passed");
    };
    cb.action=[&](const std::string& name) {
        if(name=="unlock") open=true;
        if(name=="pass") passed=true;
        actions.push_back(name);
    };
    Conversation c;
    require(c.start(d,cb) && c.entry==0 && c.active && c.replies==std::vector<std::size_t>({1,0}));
    rejects([&]{ c.start(d,cb); });
    rejects([&]{ c.advance(d,2,cb); });
    require(c.advance(d,1,cb) && c.entry==0); // cycle advances by one choice
    require(c.advance(d,0,cb) && c.entry==2 && c.replies.empty());
    require(!c.advance(d,0,cb) && !c.active && !c.advance(d,0,cb));
    require(actions==std::vector<std::string>({"unlock","unlock","pass","done"}));
    require(c.start(d,cb));
    c.abort(d,cb);
    c.abort(d,cb);
    require(!c.active && actions.size()==6 && actions.back()=="abort");
    d.starts={{0,"locked"}};
    require(!c.start(d,cb) && !c.active);
    d.starts={{1,""},{0,""}};
    d.entries[1].speaker="companion";
    cb.speaker=[](const std::string&){return false;};
    require(c.start(d,cb) && c.entry==0);
    c.abort(d,cb);
    cb.speaker=[](const std::string& tag){return tag=="companion";};
    require(c.start(d,cb) && c.entry==1);
    c.abort(d,cb);
    rejects([&]{ parse_dialog({}); });
    rejects([&]{ parse_dialog({'D','L','G',' ','V','3','.','2'}); });
    ObjectSpawn trigger;
    trigger.polygon={{4,8,0},{4,1,0},{1,1,0},{1,5,0},{2,4,0}};
    require(trigger.contains(3,4) && !trigger.contains(2,6) && !trigger.contains(0,4));
}

void test_dialog_pc(const std::filesystem::path& root) {
    using namespace k1;
    Resources db(root);
    const auto m=load_module(root,"end_m01aa",&db);
    require(m.objects.size()==218 && m.cameras.size()==40 && m.path_points.size()==77);
    require(m.has(m.on_enter,2010,&db) && m.has("end_trask01",2029));
    auto d=load_dialog(m,db,"end_trask01");
    require(d.starts.size()==19 && d.entries.size()>55 && d.replies.size()>71);
    Conversation c;
    DialogCallbacks cb;
    std::string fired;
    cb.condition=[&](const std::string& s){return s==d.starts.front().active;};
    cb.action=[&](const std::string& s){fired=s;};
    require(c.start(d,cb) && c.entry==54 && c.replies.front()==71 && !fired.empty());
    require(m.has(fired,2010,&db) && c.advance(d,0,cb) && c.entry==55);
    c.abort(d,cb);
    cb.condition={};
    require(c.start(d,cb) && c.entry==0 && !d.entries[c.entry].text.empty());
    require(!c.advance(d,0,cb));
    auto raw=m.read("end_trask01",2029);
    for (auto i : {8,16,24,32,40,48}) {
        auto broken=raw;
        std::fill_n(broken.begin()+i,4,255);
        rejects([&]{parse_dialog(broken,&db);});
    }
    raw.pop_back();
    rejects([&]{parse_dialog(raw,&db);});
    if(!db.has("g_w_blstrpstl001",2025)) return; // 0.3.0 room-only fixture
    if(std::filesystem::exists(root/"modules"/"tat_m20aa.rim")) {
        const auto sand=load_module(root,"tat_m20aa",&db);
        auto guard=load_dialog(sand,db,"tat20_09first_01");
        bool translator=false;
        cb.speaker=[&](const std::string& tag){return tag!="HK47" || translator;};
        require(c.start(guard,cb) && c.advance(guard,0,cb) && c.entry==1);
        c.abort(guard,cb);
        translator=true;
        require(c.start(guard,cb) && c.advance(guard,0,cb) && c.entry==4);
        c.abort(guard,cb);
        cb.speaker={};
    }
    std::size_t areas=0, objects=0, dialogs=0, entries=0, replies=0, items=0;
    std::size_t script_refs=0,empty_refs=0,cross_refs=0,unresolved=0;
    std::set<std::string> mounted_elsewhere;
    std::map<std::string,std::size_t> absent;
    auto audit=[&](const Module& area,const Dialog& graph) {
        auto check=[&](const std::string& script) {
            if(script.empty())return;
            ++script_refs;
            if(!area.has(script,2010,&db))++absent[script];
        };
        for(const auto& link:graph.starts)check(link.active);
        for(const auto* list:{&graph.entries,&graph.replies})for(const auto& n:*list){
            check(n.script);
            for(const auto& link:n.links)check(link.active);
        }
    };
    for (auto& f:std::filesystem::directory_iterator(root/"modules")) {
        auto name=f.path().stem().string();
        auto ext=f.path().extension().string();
        if ((ext!=".rim" && ext!=".RIM") ||
            (name.size()>=2 && (name.substr(name.size()-2)=="_s" || name.substr(name.size()-2)=="_S"))) continue;
        auto area=load_module(root,name,&db);
        ++areas; objects+=area.objects.size();
        for (const auto& o:area.objects)
            for (const auto& i:o.items) {
                require(!area.item(i.resref,&db).resref.empty());
                ++items;
            }
        for (const auto& file:area.files) {
            if (file.first.second==2010) mounted_elsewhere.insert(file.first.first);
            if (file.first.second!=2029) continue;
            auto graph=parse_dialog(file.second,&db);
            ++dialogs; entries+=graph.entries.size(); replies+=graph.replies.size();
            audit(area,graph);
        }
    }
    if (areas==117) {
        require(objects==11857 && dialogs==1135 && entries==21581 && replies==23854 && items==5147);
        // A colliding name from another area's RIM is not a safe substitute.
        for(const auto& pair:absent) {
            if(pair.first=="0")empty_refs+=pair.second;
            else if(mounted_elsewhere.count(pair.first))cross_refs+=pair.second;
            else unresolved+=pair.second;
        }
        const auto neighbor=load_module(root,"end_m01ab",&db);
        require(m.read("k_pend_carth11",2010,&db)==neighbor.read("k_pend_carth11",2010,&db));
        require(script_refs==17982 && empty_refs==11 && cross_refs==16 && unresolved==27);
        for(const auto& ref:db.names(2029)) {
            auto global=parse_dialog(db.read(ref,2029),&db);
            ++dialogs; entries+=global.entries.size(); replies+=global.replies.size();
        }
        require(dialogs==1167 && entries==24339 && replies==27465);
    }
}
