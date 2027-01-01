#include "session.hpp"
#include "pack.hpp"
#include <stdexcept>
#include <fstream>
#include <iostream>
#include <chrono>
#include <algorithm>
#include <cmath>
namespace fs=std::filesystem;
void test_install(const fs::path&);
void test_resources();
void test_module(const fs::path&);
void test_geometry();
void test_ncs();
void test_ncs_pc(const fs::path&);
void test_dialog();
void test_dialog_pc(const fs::path&);
void test_effects_pc(const fs::path&);
void test_chargen_pc(const fs::path&);
void test_inventory_pc(const fs::path&);
void test_save_pc(const fs::path&);
void test_campaign_pc(const fs::path&);
void test_bitmaps();
void test_profile(const fs::path&);
void test_menu_pc(const fs::path&);
void test_endings_pc(const fs::path&);
void test_story_pc(const fs::path&,const fs::path&);
void test_areas_pc(const fs::path&,const fs::path&);
void test_controller_pc(const fs::path&);
void test_minigames_pc(const fs::path&);
void test_navigation_pc(const fs::path&);
void test_automap_pc(const fs::path&);
void test_gui_pc(const fs::path&);
void test_combat_view_pc(const fs::path&);
void test_upgrade_pc(const fs::path&);
void test_galaxy_pc(const fs::path&);
void test_pazaak();
void test_pazaak_pc(const fs::path&);
void test_progression_pc(const fs::path&);
void test_walk();
void test_walk_pc(const fs::path&);
void test_geometry_pc(const fs::path&);
static void require(bool value, const char* msg) {
    if(!value) throw std::runtime_error(msg);
}
static void test_rules() {
    using namespace k1;
    Rules r;
    r.skills={{"A",Dex,true,true,true,true},{"B",Int,false,true,true,false},{"C",Con,false,false,false,false}};
    Profession a,b;
    a.skill_base=2;a.skills={{true,true,1},{true,false,2},{}};
    b.skill_base=6;b.skills={{true,false,1},{true,true,2},{}};
    a.progression[0]={1,2,0,0};b.progression[0]={0,0,2,1};
    r.classes={a,b};r.validate();
    auto c=new_character(r,0,{12,9,14,14,11,8});
    require(c.level()==1 && c.points==12 && c.attacks(r)==1,"Initial level");
    require(c.modifier(Dex)==-1 && c.modifier(Con)==2 && c.skill_value(r,0)==-1,"Modifiers");
    require(c.usable(r,0) && !c.usable(r,1) && !c.increase(r,2) && !c.increase(r,1000),"Skill flags");
    require(c.increase(r,1) && c.increase(r,1) && c.points==8 && !c.increase(r,1),"Cross-class skill cap");
    require(!c.decrease(r,1,2) && c.decrease(r,1,1) && c.points==10,"Rank floor");
    c.recommend(r,0,true);
    require(c.ranks[0]==4 && c.ranks[1]==2 && c.points==4,"Recommendations");
    c.advance(r,1);
    require(c.points==8 && c.level()==2 && c.skill_cost(r,1)==1 && c.skill_cap(r,1)==5,"Multiclass");
    const auto stats=c.bonuses(r);
    require(stats.attack==1 && stats.fortitude==4 && stats.reflex==0 && stats.will==2,"Saving throws");
    c.advance(r,0);
    require(c.level()==3 && c.count==2 && c.classes[1].level==2,"Original class advancement");
    for(int i=3;i<20;++i) c.advance(r,1);
    try { c.advance(r,0); } catch(const std::invalid_argument&) { return; }
    throw std::runtime_error("Level cap");
}
static void test_private(const fs::path& root) {
    auto s=k1::load_session(root);
    require(s.keys==25836 && s.rules.classes.size()==9 && s.rules.skills.size()==8,"GOG rules");
    require(s.area.rooms.size()==15 && s.area.creatures.size()==26 && s.area.doors==15 && s.area.placeables==60,"GOG module");
    k1::Position player{s.area.entry.x,s.area.entry.y,s.area.entry.z};
    require(s.walk.count()==540 && s.walk.snap(player),"GOG walkmesh or entry");
    for(int frame=0;frame<600;++frame) s.walk.move(player,.10f,0);
    require(player.x>48.f && player.x<49.1f,"Expected Endar Spire corridor wall");
    for(std::size_t i=0;i<6;++i) {
        s.choose(i);
        auto id=s.rules.choices[i].profession;
        auto& c=s.hero;
        const unsigned points[]={4,20,24};
        require(id<3 && c.points==points[id],"GOG recommended skill pool");
        c.recommend(s.rules,id,true);
        require(!c.points,"GOG recommended allocation");
        unsigned spent=0;
        for(std::size_t j=0;j<c.ranks.size();++j) {
            require(c.ranks[j]<=c.skill_cap(s.rules,j),"Rank cap");
            spent+=c.ranks[j]*c.skill_cost(s.rules,j);
            while(c.decrease(s.rules,j)) {}
        }
        require(c.points==points[id] && spent==points[id],"GOG refund");
    }
    std::cout<<s.keys<<" resources, "<<s.geometry.rooms<<" rooms, "<<s.geometry.vertices.size()<<" vertices, "
             <<s.geometry.indices.size()/3<<" triangles. Entry "<<s.area.entry.x<<" "<<s.area.entry.y<<" "<<s.area.entry.z
             <<" facing "<<s.area.entry.dir_x<<" "<<s.area.entry.dir_y<<"\n";
}
struct Temp {
    fs::path path=fs::temp_directory_path()/("native-pc-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Temp(){if(!fs::create_directory(path)) throw std::runtime_error("Cannot create test path");}
    ~Temp(){std::error_code err;fs::remove_all(path,err);}
};
int main(int argc,char** argv) {
    try {
        Temp tmp;
        test_resources(); test_module(tmp.path); test_geometry(); test_rules(); test_walk();test_dialog();test_ncs();test_bitmaps();test_pazaak();
        test_install(tmp.path);test_profile(tmp.path);
        auto bad=tmp.path/"invalid.pack";
        std::ofstream(bad,std::ios::binary).write("K1PC0002\x33\x00\x00\x00\x01",13);
        bool rejected=false;
        try {k1::unpack_pc(bad,tmp.path/"bad");}catch(const std::runtime_error&){rejected=true;}
        require(rejected && !fs::exists(tmp.path/"bad"),"Incomplete pack accepted or not cleaned");
        if(argc>=2) {test_private(argv[1]);test_geometry_pc(argv[1]);test_walk_pc(argv[1]);test_dialog_pc(argv[1]);test_ncs_pc(argv[1]);
            test_chargen_pc(argv[1]);test_effects_pc(argv[1]);test_inventory_pc(argv[1]);test_campaign_pc(argv[1]);test_progression_pc(argv[1]);test_save_pc(argv[1]);test_pazaak_pc(argv[1]);test_controller_pc(argv[1]);test_minigames_pc(argv[1]);test_navigation_pc(argv[1]);test_automap_pc(argv[1]);test_gui_pc(argv[1]);test_combat_view_pc(argv[1]);test_upgrade_pc(argv[1]);test_galaxy_pc(argv[1]);}
        if(argc>=4&&std::string(argv[3])=="--story"){
            test_menu_pc(argv[1]);test_story_pc(argv[1],tmp.path);
            test_endings_pc(argv[1]);
        }
        if(argc>=5&&std::string(argv[4])=="--areas")test_areas_pc(argv[1],tmp.path);
        if(argc>=3) {
            k1::unpack_pc(argv[2],tmp.path/"small");
            test_private(tmp.path/"small");
            fs::copy_file(argv[2],bad,fs::copy_options::overwrite_existing);
            std::fstream stream(bad,std::ios::in|std::ios::out|std::ios::binary);
            stream.seekp(20);stream.put('\0');stream.close();
            bool failed=false;
            try{k1::unpack_pc(bad,tmp.path/"broken");}catch(const std::runtime_error&){failed=true;}
            require(failed && !fs::exists(tmp.path/"broken"),"CRC error handling");
        }
        std::cout<<"Native x64 tests passed\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
